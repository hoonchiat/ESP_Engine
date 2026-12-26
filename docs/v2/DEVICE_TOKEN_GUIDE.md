# ESP_Engine — Setting the Device Token (plain-language guide)

The **device token** is an optional password that protects an ESP_Engine unit from
being *changed* by anyone else on your network. It is the simplest way to stop a
stranger (or a stray script) on the same Wi-Fi from re-programming your controller.

- **Without a token** — anyone who can open the unit's web page can change it.
- **With a token** — people can still *watch* the unit (the dashboard, live values,
  BACnet reads all keep working), but **making a change requires the token**.

This guide is written for a non-technical operator. It walks through putting a token
on a unit, using it in your browser, checking it, and changing or removing it.

For the wider security picture, see **[SECURITY.md](SECURITY.md)**.

---

## 1. The one idea to understand first

The token lives **on the device**, and there are two separate jobs:

| Job | Where you do it | How often |
| --- | --- | --- |
| **① Put the token on the device** | Over the USB cable (while flashing, or from the serial console) | Once per device |
| **② Enter the token in your browser** | On the unit's web page (the lock icon) | Once per browser/computer |

> **Important:** typing the token into the web page (job ②) does **not** put it on the
> device. It only tells *your browser* the password so it can make changes. The token
> is placed on the device over USB (job ①). This is deliberate — it means someone who
> can only reach the web page cannot set or change the device's password.

Everything below is just these two jobs, in detail.

---

## 2. Put a token on your devices (job ①)

You have two ways. Use **2A** if you're flashing the units anyway (easiest). Use
**2B** for a unit that is already running.

### 2A. The easy way — during flashing (web flasher)

The web flasher can apply Wi-Fi **and** a shared token to every new or erased board as you flash it. A board that
you update with **Update and keep** keeps the Wi-Fi and token it has.

1. Download the flasher, `ESP_Engine-flasher.html`, from the
   [release](https://github.com/hoonchiat/ESP_Engine/releases/tag/v2.1.0) and open it in **Chrome** or
   **Edge**.
2. In **step 2 · Provisioning**, leave **"Provision over the serial console after
   flashing"** ticked.
3. Fill in:
   - **Wi-Fi SSID** and **Wi-Fi password** — your network.
   - **Cluster token** — click **Generate** to make a strong random one (or type your
     own: **at least 8 characters** with a few different characters — the unit rejects
     trivially weak tokens). **Write it down / save it** — you'll need it in the browser
     later, and it is not shown again.
4. Flash each board as normal (step 3 onward). After each board finishes, it is
   automatically given the Wi-Fi, a unique hostname (`ESP32_<MAC>`), **and the token**.
5. Use the **same token for every board** in the group — that's what lets the units
   read and write each other's values.

That's it — each flashed unit now requires that token for changes.

### 2B. For a unit that is already running — the serial console

If a unit is already set up and you don't want to re-flash it, set the token over the
USB serial console.

1. Plug the unit into your PC with a USB cable.
2. Open a **serial terminal** (e.g. PuTTY, or the Arduino IDE's *Serial Monitor*) on the
   board's COM port at **115200 baud**.
3. Type this and press Enter (replace `MyToken123` with your real token):

   ```
   auth set MyToken123
   ```

   The unit replies:

   ```
   auth: token set
   ```

4. Done. To double-check, type `auth` and press Enter — it should reply `auth: set`.

> Tip: pick the **same token** you used on your other units so they can still talk to
> each other.

---

## 3. Enter the token in your browser (job ②)

Once a unit has a token, you'll be asked for it the first time you try to make a change.
You can also enter it up front:

1. Open the unit's page in your browser (e.g. `http://10.172.1.132/` or
   `http://esp32_6ce0.local/`).
2. Look at the **lock icon** at the **top-right** of the toolbar (button labelled
   **"Access token"**). Its shape and colour tell you the unit's state:

   | Lock icon | Meaning | What to do |
   | --- | --- | --- |
   | **Open padlock, grey** | The unit has **no token** (open to everyone) | Nothing needed — changes already work |
   | **Open padlock, amber** | The unit **needs a token** and your browser doesn't have the right one | Click it and enter the token |
   | **Closed padlock, green** | You have the **correct token** — you're authorised | Nothing needed — changes work |

3. To enter it: click the lock icon. A box titled **"Device access token"** appears.
   **Paste** the token and click **Save**.
4. The lock turns **green** (closed) — you can now make changes. Your browser remembers
   the token, so you won't be asked again on this computer.

---

## 4. Check whether a device has a token

- **From the browser** — open the unit's page and look at the lock icon (see the table
  above). A plain grey open padlock = no token; amber or green = a token is set.
- **From the serial console** — type `auth`:
  - `auth: set` → the unit has a token.
  - `auth: none` → the unit has no token (open).

---

## 5. Change or remove the token

This is done over the **serial console** (job ①), the same place you set it. There is
**no web-page way** to change a device's token — again, by design.

| To... | Type at the serial console |
| --- | --- |
| Set or change the token | `auth set <new-token>` |
| Remove the token (open the unit back up) | `auth clear` |

After `auth clear` the unit replies `auth: cleared` and no longer requires a token for
changes. If you change the token, remember to **update it in your browser** (click the
lock icon → paste the new one → Save) and on any peer units in the same group.

---

## 6. Tips and things to know

- **Use one shared token for a group of units.** The units read and write each other's
  values using this same token, so a group must all share it. Different groups can use
  different tokens.
- **Save the token somewhere safe.** It is shown only when you create it. If you lose
  it, set a new one with `auth set` (job ①).
- **Ten wrong tokens in a row** make the unit refuse that computer's changes for 30 seconds. Wait, then
  enter the right one.
- **The Windows program** takes the same commands, `auth`, `auth set <token>` and `auth clear`, in its
  console window.
- **Reads are always open.** Viewing the dashboard, watching live values, and BACnet
  reads work with or without a token. The token only gates **changes**.
- **This protects your local network, not the internet.** The token stops casual
  tampering by others on your Wi-Fi; it is not a substitute for keeping these units on
  a trusted network behind your router. See **[SECURITY.md](SECURITY.md)**.
- **Forgot to save it?** No problem — just set a fresh token over the serial console
  (`auth set <new-token>`) and update your browser and peer units to match.
