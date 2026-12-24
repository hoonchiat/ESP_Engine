# AI_wiresheet (the AI panel + the 16 UI / 8 AO / 8 DO board points): on for the ESP32-S3,
# opt-in elsewhere with `idf.py -DAI_WIRESHEET=ON build`. Included by the components.
if(NOT DEFINED AI_WIRESHEET)
    idf_build_get_property(chip IDF_TARGET)
    if(chip STREQUAL "esp32s3")
        set(AI_WIRESHEET ON)
    endif()
endif()
