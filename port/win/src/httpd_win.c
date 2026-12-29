// httpd_win.c - a small Winsock HTTP/1.1 + WebSocket server implementing the
// esp_http_server shim (port/win/shim/esp_http_server.h).
//
// One background thread runs a select() loop (50 ms tick) over a loopback listener
// and the live client connections. Registered URI handlers run ON that thread, so
// the single-httpd-task semantics the engine relies on hold. HTTP requests are
// answered then closed (Connection: close); a /ws request is upgraded and kept
// open. httpd_queue_work marshals a function onto the httpd thread (used by the
// engine's ws broadcaster), draining once per loop. Binds 127.0.0.1 by default so
// Windows Firewall never prompts; main can set g_httpd_bind_ip (--bind) to INADDR_ANY
// or a specific interface for LAN access and cross-device peer sharing.
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <process.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdint.h>

#include "esp_http_server.h"
#include "esp_log.h"

#define MAXCONN     32
#define WORKQ_MAX   128
#define RBUF_MAX    (256 * 1024)   // cap for request headers+leftover (program POST body is pulled, not buffered)

uint16_t g_httpd_default_port = 80;
const char *g_httpd_bind_ip = NULL;   // NULL/"" => loopback; see esp_http_server.h

typedef struct {
    SOCKET sock;
    int    id;            // synthetic sockfd handed to the app (nonzero; 0 = "empty slot")
    int    in_use;
    int    is_ws;
    int    want_close;
    ULONGLONG since;      // when it connected: a request must be complete soon after

    char  *rbuf;          // HTTP header accumulation
    size_t rlen, rcap;

    int    method;
    char   path[512];
    char   query[1024];
    char  *hdr_block;     // into rbuf, NUL-terminated at the header terminator
    size_t content_len;
    const char *body_ptr; // leftover body bytes already in rbuf after the headers
    size_t body_avail;

    char   resp_status[64];
    char   resp_type[96];
    char  *resp_hdrs;
    size_t resp_hdrs_len, resp_hdrs_cap;
    int    replied;

    uint8_t *ws_payload;  // last received ws frame
    size_t   ws_len;
    int      ws_type;
} conn_t;

typedef struct { httpd_work_fn_t fn; void *arg; } work_t;

typedef struct httpd_server {
    SOCKET          listen_sock;
    conn_t          conns[MAXCONN];
    httpd_uri_t     handlers[32];
    int             n_handlers;
    httpd_config_t  cfg;
    HANDLE          thread;
    volatile int    running;
    int             id_ctr;
    CRITICAL_SECTION qlock;
    work_t          workq[WORKQ_MAX];
    int             q_head, q_tail;
} httpd_server_t;

static httpd_server_t *s_the_server;   // single instance (for esp_shim_close_fd)
static const char *TAG = "httpd";

// ---------------------------------------------------------------- SHA-1 + base64
typedef struct { uint32_t h[5]; uint64_t len; uint8_t buf[64]; size_t n; } sha1_t;
static void sha1_init(sha1_t *s) {
    s->h[0]=0x67452301; s->h[1]=0xEFCDAB89; s->h[2]=0x98BADCFE; s->h[3]=0x10325476; s->h[4]=0xC3D2E1F0;
    s->len=0; s->n=0;
}
static void sha1_block(sha1_t *s, const uint8_t *p) {
    uint32_t w[80];
    for (int i=0;i<16;i++) w[i]=(p[i*4]<<24)|(p[i*4+1]<<16)|(p[i*4+2]<<8)|p[i*4+3];
    for (int i=16;i<80;i++){ uint32_t x=w[i-3]^w[i-8]^w[i-14]^w[i-16]; w[i]=(x<<1)|(x>>31); }
    uint32_t a=s->h[0],b=s->h[1],c=s->h[2],d=s->h[3],e=s->h[4];
    for (int i=0;i<80;i++){
        uint32_t f,k;
        if      (i<20){ f=(b&c)|((~b)&d);        k=0x5A827999; }
        else if (i<40){ f=b^c^d;                 k=0x6ED9EBA1; }
        else if (i<60){ f=(b&c)|(b&d)|(c&d);     k=0x8F1BBCDC; }
        else          { f=b^c^d;                 k=0xCA62C1D6; }
        uint32_t t=((a<<5)|(a>>27))+f+e+k+w[i]; e=d; d=c; c=(b<<30)|(b>>2); b=a; a=t;
    }
    s->h[0]+=a; s->h[1]+=b; s->h[2]+=c; s->h[3]+=d; s->h[4]+=e;
}
static void sha1_update(sha1_t *s, const uint8_t *p, size_t n) {
    s->len += n;
    while (n) { size_t k=64-s->n; if (k>n) k=n; memcpy(s->buf+s->n,p,k); s->n+=k; p+=k; n-=k; if (s->n==64){ sha1_block(s,s->buf); s->n=0; } }
}
static void sha1_final(sha1_t *s, uint8_t out[20]) {
    uint64_t bits = s->len * 8;
    uint8_t pad = 0x80; sha1_update(s,&pad,1);
    uint8_t z = 0; while (s->n != 56) sha1_update(s,&z,1);
    uint8_t lb[8]; for (int i=0;i<8;i++) lb[i]=(uint8_t)(bits>>(56-i*8)); sha1_update(s,lb,8);
    for (int i=0;i<5;i++){ out[i*4]=s->h[i]>>24; out[i*4+1]=s->h[i]>>16; out[i*4+2]=s->h[i]>>8; out[i*4+3]=s->h[i]; }
}
static void b64(const uint8_t *in, size_t n, char *out) {
    static const char t[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t i=0,o=0;
    while (i+3<=n){ uint32_t x=(in[i]<<16)|(in[i+1]<<8)|in[i+2]; out[o++]=t[(x>>18)&63]; out[o++]=t[(x>>12)&63]; out[o++]=t[(x>>6)&63]; out[o++]=t[x&63]; i+=3; }
    size_t r=n-i;
    if (r==1){ uint32_t x=in[i]<<16; out[o++]=t[(x>>18)&63]; out[o++]=t[(x>>12)&63]; out[o++]='='; out[o++]='='; }
    else if (r==2){ uint32_t x=(in[i]<<16)|(in[i+1]<<8); out[o++]=t[(x>>18)&63]; out[o++]=t[(x>>12)&63]; out[o++]=t[(x>>6)&63]; out[o++]='='; }
    out[o]=0;
}
static void ws_accept(const char *key, char *out28) {
    char cat[160];
    snprintf(cat,sizeof cat,"%s258EAFA5-E914-47DA-95CA-C5AB0DC85B11",key);
    sha1_t s; sha1_init(&s); sha1_update(&s,(const uint8_t*)cat,strlen(cat));
    uint8_t d[20]; sha1_final(&s,d); b64(d,20,out28);
}

// ---------------------------------------------------------------- socket helpers
static int send_all(SOCKET s, const char *buf, size_t len) {
    size_t off=0;
    while (off<len){ int n=send(s, buf+off, (int)(len-off), 0); if (n==SOCKET_ERROR || n==0) return -1; off+=(size_t)n; }
    return 0;
}
#define REQ_TIME_MS 10000                 // for all of one frame, or of one request's headers
static int recv_n(SOCKET s, void *buf, size_t n, ULONGLONG until) {
    size_t off=0; char *p=buf;
    while (off<n){ int r=recv(s, p+off, (int)(n-off), 0); if (r<=0 || GetTickCount64()>until) return -1; off+=(size_t)r; }
    return 0;
}
static char *find_seq(char *buf, size_t len, const char *seq, size_t sl) {
    if (len<sl) return NULL;
    for (size_t i=0;i+sl<=len;i++) if (memcmp(buf+i,seq,sl)==0) return buf+i;
    return NULL;
}
static int find_hdr(const char *block, const char *field, char *out, size_t outlen) {
    if (!block) return -1;
    size_t fl=strlen(field);
    const char *p=block;
    while (p && *p) {
        const char *eol=strstr(p,"\r\n");
        size_t llen = eol ? (size_t)(eol-p) : strlen(p);
        if (llen>fl && p[fl]==':' && strncasecmp(p,field,fl)==0) {
            const char *v=p+fl+1; size_t vl=llen-fl-1;
            while (vl && (*v==' '||*v=='\t')){ v++; vl--; }
            if (out && outlen){ size_t k = vl<outlen-1?vl:outlen-1; memcpy(out,v,k); out[k]=0; }  // outlen>0: avoid size_t underflow
            return (int)vl;
        }
        if (!eol) break;
        p=eol+2;
    }
    return -1;
}

// ---------------------------------------------------------------- conn table
static conn_t *conn_by_id(httpd_server_t *sv, int id) {
    for (int i=0;i<MAXCONN;i++) if (sv->conns[i].in_use && sv->conns[i].id==id) return &sv->conns[i];
    return NULL;
}
static conn_t *conn_alloc(httpd_server_t *sv, SOCKET s) {
    for (int i=0;i<MAXCONN;i++) if (!sv->conns[i].in_use) {
        conn_t *c=&sv->conns[i];
        memset(c,0,sizeof *c);
        // Allocate ids at/above 0x40000000 so a connection id is never mistaken for
        // a real Winsock SOCKET (which are small) by esp_shim_close_fd().
        c->sock=s; c->in_use=1; c->since=GetTickCount64(); c->id=0x40000000 | (++sv->id_ctr);
        return c;
    }
    return NULL;
}
static void conn_teardown(httpd_server_t *sv, conn_t *c) {
    if (!c->in_use) return;
    int id=c->id;
    // Let the app's close hook run first (it clears any /ws slot and closes the
    // socket via esp_shim_close_fd, which sets c->sock = INVALID_SOCKET).
    if (sv->cfg.close_fn) sv->cfg.close_fn((httpd_handle_t)sv, id);
    if (c->sock != INVALID_SOCKET) closesocket(c->sock);     // else the hook has closed it
    free(c->rbuf); free(c->resp_hdrs); free(c->ws_payload);
    memset(c,0,sizeof *c);
    c->sock=INVALID_SOCKET;
}

// ---------------------------------------------------------------- response build
static void resp_reset(conn_t *c) {
    strcpy(c->resp_status,"200 OK");
    strcpy(c->resp_type,"text/html");
    c->resp_hdrs_len=0;
    if (c->resp_hdrs) c->resp_hdrs[0]=0;
    c->replied=0;
}
static esp_err_t resp_flush(conn_t *c, const char *body, int len) {
    if (c->replied) return ESP_OK;
    if (len<0) len = body ? (int)strlen(body) : 0;
    size_t cap = 256 + c->resp_hdrs_len;
    char *head = malloc(cap);
    if (!head) { c->replied=1; return ESP_FAIL; }
    int hn = snprintf(head, cap,
        "HTTP/1.1 %s\r\nContent-Type: %s\r\n%sContent-Length: %d\r\nConnection: close\r\n\r\n",
        c->resp_status, c->resp_type, c->resp_hdrs ? c->resp_hdrs : "", len);
    esp_err_t r = ESP_OK;
    if (hn<0 || hn>=(int)cap || send_all(c->sock, head, (size_t)hn)!=0) r=ESP_FAIL;  // hn>=cap => header truncated
    else if (len>0 && send_all(c->sock, body, (size_t)len)!=0) r=ESP_FAIL;
    free(head);
    c->replied=1;
    return r;
}

// ---------------------------------------------------------------- shim: response
esp_err_t httpd_resp_set_status(httpd_req_t *r, const char *status) {
    conn_t *c=r->aux; strncpy(c->resp_status,status,sizeof c->resp_status-1); c->resp_status[sizeof c->resp_status-1]=0; return ESP_OK;
}
esp_err_t httpd_resp_set_type(httpd_req_t *r, const char *type) {
    conn_t *c=r->aux; strncpy(c->resp_type,type,sizeof c->resp_type-1); c->resp_type[sizeof c->resp_type-1]=0; return ESP_OK;
}
esp_err_t httpd_resp_set_hdr(httpd_req_t *r, const char *field, const char *value) {
    conn_t *c=r->aux;
    size_t add = strlen(field)+2+strlen(value)+2;
    if (c->resp_hdrs_len+add+1 > c->resp_hdrs_cap) {
        size_t nc = c->resp_hdrs_cap ? c->resp_hdrs_cap*2 : 256;
        while (nc < c->resp_hdrs_len+add+1) nc*=2;
        char *nb=realloc(c->resp_hdrs,nc); if (!nb) return ESP_ERR_NO_MEM; c->resp_hdrs=nb; c->resp_hdrs_cap=nc;
    }
    c->resp_hdrs_len += (size_t)snprintf(c->resp_hdrs+c->resp_hdrs_len, c->resp_hdrs_cap-c->resp_hdrs_len,
                                         "%s: %s\r\n", field, value);
    return ESP_OK;
}
esp_err_t httpd_resp_send(httpd_req_t *r, const char *buf, int buf_len) {
    return resp_flush((conn_t*)r->aux, buf, buf_len);
}
esp_err_t httpd_resp_sendstr(httpd_req_t *r, const char *str) {
    return resp_flush((conn_t*)r->aux, str, str ? (int)strlen(str) : 0);
}

// ---------------------------------------------------------------- shim: request
// Like ESP-IDF: returns what there is, up to buf_len, and waits only for the first byte.
int httpd_req_recv(httpd_req_t *r, char *buf, size_t buf_len) {
    conn_t *c=r->aux;
    if (!c->body_avail) return recv(c->sock, buf, (int)buf_len, 0);
    size_t n = c->body_avail<buf_len ? c->body_avail : buf_len;
    memcpy(buf,c->body_ptr,n); c->body_ptr+=n; c->body_avail-=n;
    return (int)n;
}
size_t httpd_req_get_url_query_len(httpd_req_t *r) { conn_t *c=r->aux; return strlen(c->query); }
esp_err_t httpd_req_get_url_query_str(httpd_req_t *r, char *buf, size_t buf_len) {
    conn_t *c=r->aux;
    if (!c->query[0]) return ESP_ERR_NOT_FOUND;
    strncpy(buf,c->query,buf_len-1); buf[buf_len-1]=0; return ESP_OK;
}
esp_err_t httpd_query_key_value(const char *q, const char *key, char *val, size_t val_size) {
    if (!q || !key || !val || val_size==0) return ESP_ERR_INVALID_ARG;  // val_size>0: avoid size_t underflow below
    size_t kl=strlen(key); const char *p=q;
    while (p && *p) {
        const char *amp=strchr(p,'&'); size_t seg = amp ? (size_t)(amp-p) : strlen(p);
        if (seg>kl && p[kl]=='=' && strncmp(p,key,kl)==0) {
            const char *v=p+kl+1; size_t vl=seg-kl-1; size_t n = vl<val_size-1?vl:val_size-1;
            memcpy(val,v,n); val[n]=0; return ESP_OK;
        }
        if (!amp) break;
        p=amp+1;
    }
    return ESP_ERR_NOT_FOUND;
}
size_t httpd_req_get_hdr_value_len(httpd_req_t *r, const char *field) {
    conn_t *c=r->aux; int n=find_hdr(c->hdr_block,field,NULL,0); return n<0 ? 0 : (size_t)n;
}
esp_err_t httpd_req_get_hdr_value_str(httpd_req_t *r, const char *field, char *val, size_t val_size) {
    conn_t *c=r->aux; return find_hdr(c->hdr_block,field,val,val_size)>=0 ? ESP_OK : ESP_ERR_NOT_FOUND;
}
int httpd_req_to_sockfd(httpd_req_t *r) { conn_t *c=r->aux; return c->id; }

// ---------------------------------------------------------------- shim: websocket
esp_err_t httpd_ws_recv_frame(httpd_req_t *r, httpd_ws_frame_t *pkt, size_t max_len) {
    conn_t *c=r->aux;
    if (max_len==0) { pkt->type=(httpd_ws_type_t)c->ws_type; pkt->len=c->ws_len; pkt->final=true; return ESP_OK; }
    size_t n = c->ws_len<max_len ? c->ws_len : max_len;
    if (pkt->payload && n) memcpy(pkt->payload, c->ws_payload, n);
    pkt->len=n; pkt->type=(httpd_ws_type_t)c->ws_type;
    return ESP_OK;
}
esp_err_t httpd_ws_send_frame_async(httpd_handle_t hd, int sockfd, httpd_ws_frame_t *frame) {
    httpd_server_t *sv=hd;
    conn_t *c=conn_by_id(sv,sockfd);
    if (!c || !c->is_ws || c->sock==INVALID_SOCKET) return ESP_FAIL;
    size_t len=frame->len;
    uint8_t hdr[10]; size_t hl=0;
    hdr[0]=0x80 | (frame->type & 0x0f);        // FIN + opcode
    if (len<126)        { hdr[1]=(uint8_t)len; hl=2; }
    else if (len<65536) { hdr[1]=126; hdr[2]=(uint8_t)(len>>8); hdr[3]=(uint8_t)len; hl=4; }
    else                { hdr[1]=127; for (int i=0;i<8;i++) hdr[2+i]=(uint8_t)(len>>(56-i*8)); hl=10; }
    if (send_all(c->sock,(char*)hdr,hl)!=0) return ESP_FAIL;
    if (len && send_all(c->sock,(char*)frame->payload,len)!=0) return ESP_FAIL;
    return ESP_OK;
}
esp_err_t httpd_sess_trigger_close(httpd_handle_t hd, int sockfd) {
    httpd_server_t *sv=hd; conn_t *c=conn_by_id(sv,sockfd);
    if (c) c->want_close=1;
    return ESP_OK;
}
esp_err_t httpd_queue_work(httpd_handle_t hd, httpd_work_fn_t fn, void *arg) {
    httpd_server_t *sv=hd;
    esp_err_t r=ESP_OK;
    EnterCriticalSection(&sv->qlock);
    int next=(sv->q_tail+1)%WORKQ_MAX;
    if (next==sv->q_head) r=ESP_FAIL;              // full
    else { sv->workq[sv->q_tail].fn=fn; sv->workq[sv->q_tail].arg=arg; sv->q_tail=next; }
    LeaveCriticalSection(&sv->qlock);
    return r;
}
static void drain_work(httpd_server_t *sv) {
    for (;;) {
        work_t w;
        EnterCriticalSection(&sv->qlock);
        if (sv->q_head==sv->q_tail) { LeaveCriticalSection(&sv->qlock); break; }
        w=sv->workq[sv->q_head]; sv->q_head=(sv->q_head+1)%WORKQ_MAX;
        LeaveCriticalSection(&sv->qlock);
        if (w.fn) w.fn(w.arg);
    }
}

// close() redirect from lwip/sockets.h. Two kinds of fd arrive here:
//   * a synthetic httpd connection id (>= 0x40000000, from web_api_on_sock_close's
//     /ws close hook) -> close that connection's real socket and mark it so teardown
//     won't double-close.
//   * a real Winsock SOCKET (bacnet_bridge.c / peer-net closing their own sockets)
//     -> closesocket() directly.
int esp_shim_close_fd(int fd) {
    if ((unsigned)fd >= 0x40000000u) {
        httpd_server_t *sv=s_the_server;
        if (!sv) return 0;
        conn_t *c=conn_by_id(sv,fd);
        if (c && c->sock!=INVALID_SOCKET) { closesocket(c->sock); c->sock=INVALID_SOCKET; }
        return 0;
    }
    return closesocket((SOCKET)fd);
}

int esp_shim_getpeername(int fd, void *addr, int *len) {
    conn_t *c = s_the_server ? conn_by_id(s_the_server,fd) : NULL;
    return c ? getpeername(c->sock,(struct sockaddr*)addr,len) : -1;
}

// ---------------------------------------------------------------- dispatch
static const httpd_uri_t *match_handler(httpd_server_t *sv, const char *path, int method) {
    for (int i=0;i<sv->n_handlers;i++)
        if (sv->handlers[i].method==method && strcmp(sv->handlers[i].uri,path)==0) return &sv->handlers[i];
    return NULL;
}
static int ws_upgrade(conn_t *c) {
    char key[128];
    if (find_hdr(c->hdr_block,"Sec-WebSocket-Key",key,sizeof key)<0) return -1;
    char accept[40]; ws_accept(key,accept);
    char resp[256];
    int n=snprintf(resp,sizeof resp,
        "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: %s\r\n\r\n", accept);
    return (n>0 && n<(int)sizeof resp && send_all(c->sock,resp,(size_t)n)==0) ? 0 : -1;
}
// parse the accumulated request; returns 0 ok, -1 malformed. term points at the
// "\r\n\r\n". Fills method/path/query/hdr_block/content_len/body_ptr/avail.
static int parse_request(conn_t *c, char *term) {
    char *rl = find_seq(c->rbuf,(size_t)(term-c->rbuf),"\r\n",2);
    if (!rl) return -1;
    size_t rl_len=(size_t)(rl-c->rbuf);
    char line[1700]; if (rl_len>=sizeof line) rl_len=sizeof line-1; memcpy(line,c->rbuf,rl_len); line[rl_len]=0;
    char method[12]={0}, target[1600]={0};
    if (sscanf(line,"%11s %1599s",method,target)!=2) return -1;
    if      (!strcmp(method,"GET"))     c->method=HTTP_GET;
    else if (!strcmp(method,"POST"))    c->method=HTTP_POST;
    else if (!strcmp(method,"OPTIONS")) c->method=HTTP_OPTIONS;
    else if (!strcmp(method,"DELETE"))  c->method=HTTP_DELETE;
    else if (!strcmp(method,"PUT"))     c->method=HTTP_PUT;
    else                                c->method=-1;
    char *qm=strchr(target,'?');
    if (qm){ *qm=0; strncpy(c->query,qm+1,sizeof c->query-1); c->query[sizeof c->query-1]=0; } else c->query[0]=0;
    strncpy(c->path,target,sizeof c->path-1); c->path[sizeof c->path-1]=0;
    *term=0;                                   // NUL-terminate the header block
    c->hdr_block = rl+2;
    c->body_ptr  = term+4;
    c->body_avail= c->rlen - (size_t)((term+4)-c->rbuf);
    char cl[24]; c->content_len = (find_hdr(c->hdr_block,"Content-Length",cl,sizeof cl)>=0) ? (size_t)strtoul(cl,NULL,10) : 0;
    return 0;
}
static void dispatch_http(httpd_server_t *sv, conn_t *c) {
    const httpd_uri_t *h = match_handler(sv, c->path, c->method);
    httpd_req_t req; memset(&req,0,sizeof req);
    req.handle=(httpd_handle_t)sv; req.method=c->method; req.uri=c->path;
    req.content_len=c->content_len; req.aux=c; req.user_ctx = h ? h->user_ctx : NULL;
    resp_reset(c);

    if (h && h->is_websocket) {
        if (ws_upgrade(c)==0) {
            c->is_ws=1; req.method=HTTP_GET;
            if (h->handler(&req)!=ESP_OK) c->want_close=1;   // handler rejected (e.g. cross-site)
        } else {
            c->want_close=1;
        }
        return;                                              // keep the socket open if upgraded
    }
    if (h) {
        esp_err_t r = h->handler(&req);
        if (!c->replied) { if (r!=ESP_OK) strcpy(c->resp_status,"500 Internal Server Error"); resp_flush(c,"",0); }
    } else {
        strcpy(c->resp_status,"404 Not Found");
        strcpy(c->resp_type,"text/plain");
        resp_flush(c,"Not Found",9);
    }
    c->want_close=1;                                         // HTTP: one request per connection
}

// read exactly one WebSocket frame (client->server, masked) and dispatch it
static void ws_readable(httpd_server_t *sv, conn_t *c) {
    uint8_t h2[2];
    ULONGLONG until=GetTickCount64()+REQ_TIME_MS;
    if (recv_n(c->sock,h2,2,until)!=0) { c->want_close=1; return; }
    int opcode = h2[0] & 0x0f;
    int masked = h2[1] & 0x80;
    uint64_t len = h2[1] & 0x7f;
    if (len==126) { uint8_t e[2]; if (recv_n(c->sock,e,2,until)!=0){c->want_close=1;return;} len=((uint64_t)e[0]<<8)|e[1]; }
    else if (len==127) { uint8_t e[8]; if (recv_n(c->sock,e,8,until)!=0){c->want_close=1;return;} len=0; for(int i=0;i<8;i++) len=(len<<8)|e[i]; }
    uint8_t mask[4]={0,0,0,0};
    if (!masked || recv_n(c->sock,mask,4,until)!=0) { c->want_close=1; return; }   // RFC 6455: a client must mask
    if (len > 65536) { c->want_close=1; return; }            // the page sends nothing longer than a word
    uint8_t *pl=NULL;
    if (len) {
        pl=malloc((size_t)len+1);
        if (!pl) { c->want_close=1; return; }
        if (recv_n(c->sock,pl,(size_t)len,until)!=0) { free(pl); c->want_close=1; return; }
        for (uint64_t i=0;i<len;i++) pl[i]^=mask[i&3];
        pl[len]=0;
    }
    free(c->ws_payload);
    c->ws_payload=pl; c->ws_len=(size_t)len; c->ws_type=opcode;

    httpd_req_t req; memset(&req,0,sizeof req);
    req.handle=(httpd_handle_t)sv; req.method=HTTP_POST; req.uri=c->path; req.aux=c;
    // find the ws handler for this path to deliver the frame
    const httpd_uri_t *hd=NULL;
    for (int i=0;i<sv->n_handlers;i++) if (sv->handlers[i].is_websocket && !strcmp(sv->handlers[i].uri,c->path)) { hd=&sv->handlers[i]; break; }
    if (hd) { if (hd->handler(&req)!=ESP_OK) c->want_close=1; }
    if (opcode==0x8) c->want_close=1;                        // CLOSE
}

static void conn_recv_http(httpd_server_t *sv, conn_t *c) {
    char tmp[8192];
    int n=recv(c->sock,tmp,sizeof tmp,0);
    if (n<=0) { c->want_close=1; return; }
    if (c->rlen+(size_t)n+1 > c->rcap) {
        size_t nc=c->rcap?c->rcap*2:16384; while (nc<c->rlen+(size_t)n+1) nc*=2;
        if (nc>RBUF_MAX) { c->want_close=1; return; }
        char *nb=realloc(c->rbuf,nc); if (!nb){ c->want_close=1; return; } c->rbuf=nb; c->rcap=nc;
    }
    memcpy(c->rbuf+c->rlen,tmp,(size_t)n); c->rlen+=(size_t)n; c->rbuf[c->rlen]=0;
    char *term=find_seq(c->rbuf,c->rlen,"\r\n\r\n",4);
    if (!term) { if (c->rlen>32768) c->want_close=1; return; }   // headers still incomplete
    if (parse_request(c,term)!=0) { c->want_close=1; return; }
    dispatch_http(sv,c);
}

// ---------------------------------------------------------------- server thread
static unsigned __stdcall httpd_thread(void *arg) {
    httpd_server_t *sv=arg;
    while (sv->running) {
        fd_set rf; FD_ZERO(&rf);
        FD_SET(sv->listen_sock,&rf);
        SOCKET maxfd=sv->listen_sock;
        for (int i=0;i<MAXCONN;i++) if (sv->conns[i].in_use && sv->conns[i].sock!=INVALID_SOCKET) {
            FD_SET(sv->conns[i].sock,&rf);
            if (sv->conns[i].sock>maxfd) maxfd=sv->conns[i].sock;
        }
        struct timeval tv={0,50000};
        int s=select((int)maxfd+1,&rf,NULL,NULL,&tv);
        if (s>0) {
            if (FD_ISSET(sv->listen_sock,&rf)) {
                for (;;) {
                    SOCKET cs=accept(sv->listen_sock,NULL,NULL);
                    if (cs==INVALID_SOCKET) break;
                    // On Windows an accepted socket inherits the listener's non-blocking mode.
                    // Without this, a body that arrives after its headers reads as an error.
                    u_long wait=0; ioctlsocket(cs,FIONBIO,&wait);
                    // Bound blocking recv/send on the single httpd thread: a client that
                    // stalls mid-frame (slow-loris) can otherwise freeze the whole server
                    // and the live ws broadcaster. Generous (loopback/LAN frames are tiny
                    // and prompt); a wedged peer is dropped instead of hanging forever.
                    DWORD rto=5000, sto=10000;   // ms
                    setsockopt(cs,SOL_SOCKET,SO_RCVTIMEO,(const char*)&rto,sizeof rto);
                    setsockopt(cs,SOL_SOCKET,SO_SNDTIMEO,(const char*)&sto,sizeof sto);
                    if (!conn_alloc(sv,cs)) closesocket(cs);   // table full
                }
            }
            for (int i=0;i<MAXCONN;i++) {
                conn_t *c=&sv->conns[i];
                if (c->in_use && c->sock!=INVALID_SOCKET && FD_ISSET(c->sock,&rf)) {
                    if (c->is_ws) ws_readable(sv,c);
                    else          conn_recv_http(sv,c);
                }
            }
        }
        drain_work(sv);
        // A connection that never completes a request would keep one of the few places.
        for (int i=0;i<MAXCONN;i++) if (sv->conns[i].in_use && !sv->conns[i].is_ws &&
                                        GetTickCount64()-sv->conns[i].since>REQ_TIME_MS) sv->conns[i].want_close=1;
        for (int i=0;i<MAXCONN;i++) if (sv->conns[i].in_use && sv->conns[i].want_close) conn_teardown(sv,&sv->conns[i]);
    }
    return 0;
}

// ---------------------------------------------------------------- shim: lifecycle
esp_err_t httpd_start(httpd_handle_t *handle, const httpd_config_t *config) {
    static int wsa_done=0;
    if (!wsa_done) { WSADATA w; if (WSAStartup(MAKEWORD(2,2),&w)!=0) return ESP_FAIL; wsa_done=1; }

    httpd_server_t *sv=calloc(1,sizeof *sv);
    if (!sv) return ESP_ERR_NO_MEM;
    sv->cfg=*config;
    InitializeCriticalSection(&sv->qlock);
    for (int i=0;i<MAXCONN;i++) sv->conns[i].sock=INVALID_SOCKET;

    sv->listen_sock=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
    if (sv->listen_sock==INVALID_SOCKET) { DeleteCriticalSection(&sv->qlock); free(sv); return ESP_FAIL; }
    // On Windows SO_REUSEADDR would let another program take over this port.
    BOOL yes=TRUE; setsockopt(sv->listen_sock,SOL_SOCKET,SO_EXCLUSIVEADDRUSE,(char*)&yes,sizeof yes);
    struct sockaddr_in a; memset(&a,0,sizeof a);
    a.sin_family=AF_INET; a.sin_port=htons(config->server_port ? config->server_port : g_httpd_default_port);
    a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);            // default: 127.0.0.1 only (no firewall prompt)
    if (g_httpd_bind_ip && g_httpd_bind_ip[0]) {
        if (!strcasecmp(g_httpd_bind_ip,"any") || !strcasecmp(g_httpd_bind_ip,"lan") ||
            !strcmp(g_httpd_bind_ip,"0.0.0.0")) {
            a.sin_addr.s_addr = htonl(INADDR_ANY);       // all interfaces (LAN + peer sharing)
        } else {
            unsigned long v = inet_addr(g_httpd_bind_ip);
            if (v != INADDR_NONE) a.sin_addr.s_addr = (u_long)v;   // inet_addr is already network order
            else ESP_LOGE(TAG,"bad --bind address '%s'; using loopback", g_httpd_bind_ip);
        }
    }
    if (bind(sv->listen_sock,(struct sockaddr*)&a,sizeof a)!=0) {
        ESP_LOGE(TAG,"bind :%u failed (WSA %d)", (unsigned)ntohs(a.sin_port), WSAGetLastError());
        closesocket(sv->listen_sock); DeleteCriticalSection(&sv->qlock); free(sv); return ESP_FAIL;
    }
    if (listen(sv->listen_sock,8)!=0) { closesocket(sv->listen_sock); DeleteCriticalSection(&sv->qlock); free(sv); return ESP_FAIL; }
    u_long nb=1; ioctlsocket(sv->listen_sock,FIONBIO,&nb);  // non-blocking accept

    sv->running=1;
    sv->thread=(HANDLE)_beginthreadex(NULL,0,httpd_thread,sv,0,NULL);
    if (!sv->thread) { sv->running=0; closesocket(sv->listen_sock); DeleteCriticalSection(&sv->qlock); free(sv); return ESP_FAIL; }

    s_the_server=sv;
    *handle=(httpd_handle_t)sv;
    return ESP_OK;
}
esp_err_t httpd_register_uri_handler(httpd_handle_t handle, const httpd_uri_t *uri) {
    httpd_server_t *sv=handle;
    if (sv->n_handlers >= (int)(sizeof sv->handlers/sizeof sv->handlers[0])) return ESP_ERR_NO_MEM;
    sv->handlers[sv->n_handlers++]=*uri;
    return ESP_OK;
}
esp_err_t httpd_stop(httpd_handle_t handle) {
    httpd_server_t *sv=handle;
    sv->running=0;
    if (sv->thread) { WaitForSingleObject(sv->thread,2000); CloseHandle(sv->thread); }
    for (int i=0;i<MAXCONN;i++) if (sv->conns[i].in_use) conn_teardown(sv,&sv->conns[i]);
    closesocket(sv->listen_sock);
    DeleteCriticalSection(&sv->qlock);
    if (s_the_server==sv) s_the_server=NULL;
    free(sv);
    return ESP_OK;
}
