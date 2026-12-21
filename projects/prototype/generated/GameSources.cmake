if(NOT AQUANACT_PROJECT_ROOT)
    get_filename_component(AQUANACT_GAME_CODE_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
else()
    set(AQUANACT_GAME_CODE_ROOT "${AQUANACT_PROJECT_ROOT}")
endif()

set(AQUANACT_EXPLICIT_COMPONENTS TRUE)
set(GAME_SOURCES
    "${AQUANACT_GAME_CODE_ROOT}/src/CharacterEditor.cpp"
    "${AQUANACT_GAME_CODE_ROOT}/src/GameManager.cpp"
    "${AQUANACT_GAME_CODE_ROOT}/src/PlayerController.cpp"
    "${AQUANACT_GAME_CODE_ROOT}/src/PressureDoor.cpp"
    "${AQUANACT_GAME_CODE_ROOT}/src/TriggerSphereDresser.cpp"
)
