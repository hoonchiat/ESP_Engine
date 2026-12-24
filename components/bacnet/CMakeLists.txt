# Pure, host-testable BACnet protocol core (Apache-2.0, no third-party stack).
#   bacnet_tag     — APDU primitive tag codec (reused from the MS/TP sibling)
#   bacnet_bvlc    — BACnet/IP Virtual Link Control (Annex J)
#   bacnet_npdu    — network layer (clause 6)
#   bacnet_apdu    — application layer (Who-Is/I-Am, RP, RPM, WP; Rev 23)
#   bacnet_objects — the object store + object-IO vtable
idf_component_register(
    SRCS "bacnet_tag.c" "bacnet_bvlc.c" "bacnet_npdu.c" "bacnet_apdu.c" "bacnet_objects.c"
    INCLUDE_DIRS "include"
)
include("${CMAKE_CURRENT_LIST_DIR}/../../ai_wiresheet.cmake")
if(AI_WIRESHEET)
    # PUBLIC: main sees it too. Adds the board points and the BACnet objects they need.
    target_compile_definitions(${COMPONENT_LIB} PUBLIC ESP_ENGINE_BOARD_IO)
endif()
