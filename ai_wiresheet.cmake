# AI_wiresheet (the AI panel + the 16 UI / 8 AO / 8 DO board points) is on by default;
# `idf.py -DAI_WIRESHEET=OFF build` leaves it out. Included by the components
# and by port/win.
if(NOT DEFINED AI_WIRESHEET)
    set(AI_WIRESHEET ON)
endif()
