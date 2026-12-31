
# CMakeList.txt : CMake project for Graphics, include source and define
# project specific logic here.
#
cmake_minimum_required (VERSION 3.8...3.30)

# Enable Hot Reload for MSVC compilers if supported.
if (POLICY CMP0141)
  cmake_policy(SET CMP0141 NEW)
  set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "$<IF:$<AND:$<C_COMPILER_ID:MSVC>,$<CXX_COMPILER_ID:MSVC>>,$<$<CONFIG:Debug,RelWithDebInfo>:EditAndContinue>,$<$<CONFIG:Debug,RelWithDebInfo>:ProgramDatabase>>")
endif()

project ("AquanactEngine")

# Aquanact does not use C++20 modules. Disable compiler module scanning so
# Ninja does not generate unnecessary dyndep graphs for ordinary translation
# units (which can fail in older bundled Ninja versions).
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

enable_testing()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(AQUANACT_GRAPHICS_BACKEND "OpenGL" CACHE STRING "Graphics backend implementation")
set_property(CACHE AQUANACT_GRAPHICS_BACKEND PROPERTY STRINGS OpenGL)
option(AQUANACT_ENABLE_GAMEPLAY "Register optional reusable gameplay components" OFF)
if (NOT AQUANACT_GRAPHICS_BACKEND STREQUAL "OpenGL")
    message(FATAL_ERROR "Unsupported graphics backend '${AQUANACT_GRAPHICS_BACKEND}'. Only OpenGL is currently implemented.")
endif()
set(AQUANACT_GAME_EXECUTABLE_NAME "AquanactGame${CMAKE_EXECUTABLE_SUFFIX}")

if (MSVC)
    # Match the MSVC runtime used by the vcpkg binaries so debug/release and iterator
    # settings line up with the external libraries we link against.
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
endif()

# Record the vcpkg triplet so the build can log which package target it was compiled against.
set(AQUANACT_VCPKG_TARGET_TRIPLET "${VCPKG_TARGET_TRIPLET}")

set(AQUANACT_STARTER_PROJECT_ROOT "${CMAKE_SOURCE_DIR}/projects/NewProject")
set(AQUANACT_DEFAULT_PROJECT_ROOT "${AQUANACT_STARTER_PROJECT_ROOT}")
if (EXISTS "${CMAKE_SOURCE_DIR}/projects/prototype/generated/GameSources.cmake")
    set(AQUANACT_DEFAULT_PROJECT_ROOT "${CMAKE_SOURCE_DIR}/projects/prototype")
endif()

# The editor records the project selected in Project Explorer here. Watching
# the file makes the next `cmake --build` reconfigure against that project's
# source and include directories.
set(AQUANACT_PROJECT_ROOT_PREFERENCE_FILE "${CMAKE_BINARY_DIR}/aquanact_project_root.txt")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${AQUANACT_PROJECT_ROOT_PREFERENCE_FILE}")
set(AQUANACT_PROJECT_ROOT_FROM_EXPLORER FALSE)
if (EMSCRIPTEN AND AQUANACT_WEB_PROJECT_FILE)
    get_filename_component(webProjectRoot "${AQUANACT_WEB_PROJECT_FILE}" DIRECTORY)
    set(AQUANACT_PROJECT_ROOT "${webProjectRoot}" CACHE PATH "Project directory for web export" FORCE)
    set(AQUANACT_PROJECT_ROOT_FROM_EXPLORER TRUE)
elseif (EXISTS "${AQUANACT_PROJECT_ROOT_PREFERENCE_FILE}")
    file(STRINGS "${AQUANACT_PROJECT_ROOT_PREFERENCE_FILE}" AQUANACT_SAVED_PROJECT_ROOT
        LIMIT_COUNT 1)
    string(STRIP "${AQUANACT_SAVED_PROJECT_ROOT}" AQUANACT_SAVED_PROJECT_ROOT)
    if (AQUANACT_SAVED_PROJECT_ROOT)
        set(AQUANACT_PROJECT_ROOT "${AQUANACT_SAVED_PROJECT_ROOT}" CACHE PATH
            "Project directory containing src, include, and generated/GameSources.cmake" FORCE)
        set(AQUANACT_PROJECT_ROOT_FROM_EXPLORER TRUE)
    endif()
endif()

if (NOT AQUANACT_PROJECT_ROOT
	OR (AQUANACT_PROJECT_ROOT STREQUAL "${CMAKE_SOURCE_DIR}/projects/project"
		AND NOT AQUANACT_PROJECT_ROOT_FROM_EXPLORER)
	OR (AQUANACT_PROJECT_ROOT STREQUAL "${AQUANACT_STARTER_PROJECT_ROOT}"
        AND NOT AQUANACT_PROJECT_ROOT_FROM_EXPLORER))
    # Prefer the user's prototype project when it is present; otherwise use
    # the checked-in starter project.
    set(AQUANACT_PROJECT_ROOT "${AQUANACT_DEFAULT_PROJECT_ROOT}" CACHE PATH
        "Project directory containing src, include, and generated/GameSources.cmake" FORCE)
else()
    set(AQUANACT_PROJECT_ROOT "${AQUANACT_PROJECT_ROOT}" CACHE PATH
        "Project directory containing src, include, and generated/GameSources.cmake")
endif()
if (EXISTS "${AQUANACT_PROJECT_ROOT}/generated/GameSources.cmake")
    include("${AQUANACT_PROJECT_ROOT}/generated/GameSources.cmake")
else()
    # A data-only project can link the engine with an empty project registry.
    file(GLOB unlistedSources "${AQUANACT_PROJECT_ROOT}/src/*.cpp")
    if (unlistedSources)
        message(FATAL_ERROR "Project root '${AQUANACT_PROJECT_ROOT}' contains source files and needs generated/GameSources.cmake")
    endif()
    set(GAME_SOURCES)
endif()
list(FILTER GAME_SOURCES EXCLUDE REGEX "/ComponentRegistry\\.cpp$")

# The registry is project-specific generated glue, so keep it in the build
# tree instead of adding an engine-owned source file to the developer's code.
set(AQUANACT_GAME_COMPONENT_REGISTRY_SOURCE
    "${CMAKE_CURRENT_BINARY_DIR}/generated/ComponentRegistry.cpp")
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(AQUANACT_COMPONENT_DECLARATIONS)
foreach(source IN LISTS GAME_SOURCES)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}")
    file(STRINGS "${source}" declarations REGEX "^// AQUA_REGISTER_COMPONENT [A-Za-z_][A-Za-z0-9_]* [A-Za-z0-9_./-]+( SCENE)?$")
    if (NOT declarations AND NOT AQUANACT_EXPLICIT_COMPONENTS)
        get_filename_component(name "${source}" NAME_WE)
        if (EXISTS "${AQUANACT_PROJECT_ROOT}/include/${name}.h")
            set(declarations "// AQUA_REGISTER_COMPONENT ${name} ${name}.h")
            if (name STREQUAL "GameManager")
                string(APPEND declarations " SCENE")
            endif()
        endif()
    endif()
    list(APPEND AQUANACT_COMPONENT_DECLARATIONS ${declarations})
endforeach()
set(registryHeaders "#include \"Engine/Core/ComponentRegistry.h\"\n#include \"Engine/Core/ComponentFactory.h\"\n")
set(registryBody "\nvoid RegisterGameComponents()\n{\n")
if (AQUANACT_ENABLE_GAMEPLAY)
    string(APPEND registryHeaders "#include \"Engine/Gameplay/Gameplay.h\"\n")
    string(APPEND registryBody "    RegisterGameplayComponents();\n")
endif()
set(componentIds)
foreach(declaration IN LISTS AQUANACT_COMPONENT_DECLARATIONS)
    string(REGEX MATCH "^// AQUA_REGISTER_COMPONENT ([^ ]+) ([^ ]+)( SCENE)?$" match "${declaration}")
    set(name "${CMAKE_MATCH_1}")
    set(header "${CMAKE_MATCH_2}")
    set(sceneComponent false)
    if (CMAKE_MATCH_3 STREQUAL " SCENE")
        set(sceneComponent true)
    endif()
    if (name IN_LIST componentIds)
        message(FATAL_ERROR "Duplicate project component ID ${name}")
    endif()
    list(APPEND componentIds "${name}")
    string(APPEND registryHeaders "#include \"${header}\"\n")
    string(APPEND registryBody "    ComponentFactory::Instance().Register(\"${name}\", [](Entity&) { return std::make_unique<${name}>(); }, ${sceneComponent});\n")
endforeach()
file(GENERATE OUTPUT "${AQUANACT_GAME_COMPONENT_REGISTRY_SOURCE}" CONTENT "${registryHeaders}${registryBody}}\n")

set(SOURCES
    "src/Engine/Core/main.cpp"
    "src/Engine/Core/BootLog.cpp"
    "include/Engine/Core/ShaderProgram.h" "src/Engine/Core/ShaderProgram.cpp"
    "include/Engine/Core/StbImage.h" "src/Engine/Core/StbImage.cpp"
    "include/Engine/Core/Mesh.h" "src/Engine/Core/Mesh.cpp"
    "include/Engine/Core/ModelImporter.h" "src/Engine/Core/ModelImporter.cpp"
    "include/Engine/Core/Camera.h"
    "include/Engine/Core/CameraPathData.h"
    "src/Engine/Core/CameraPathData.cpp"
    "include/Engine/Core/TriggerSphere.h" "src/Engine/Core/TriggerSphere.cpp"
    "include/Engine/Core/Pickup.h"
    "include/Engine/Core/ParticleSystem.h" "src/Engine/Core/ParticleSystem.cpp"
    "include/Engine/Core/WeatherSystem.h" "src/Engine/Core/WeatherSystem.cpp"
    "include/Engine/Core/CameraController.h"
    "include/Engine/Core/CameraManager.h" "src/Engine/Core/CameraManager.cpp"
    "include/Engine/Core/EngineCamera.h" "src/Engine/Core/EngineCamera.cpp"
    "include/Engine/Core/EditorCameraController.h" "src/Engine/Core/EditorCameraController.cpp"
    "include/Engine/Core/PathedCamera.h" "src/Engine/Core/PathedCamera.cpp"
    "include/Engine/Core/Renderer.h"
    "include/Engine/Core/Axis.h" "src/Engine/Core/Axis.cpp"
    "include/Engine/Core/Grid.h" "src/Engine/Core/Grid.cpp"
    "include/Engine/Core/Texture.h"
    "include/Engine/Core/Line.h" "src/Engine/Core/Line.cpp"
    "include/Engine/Core/Debug.h" "src/Engine/Core/Debug.cpp"
    "include/Engine/UI/GameGUIAsset.h"
    "include/Engine/UI/GameGUIAssetUtils.h" "src/Engine/UI/GameGUIAssetUtils.cpp"
    "include/Engine/UI/EngineGUI.h" "src/Engine/UI/EngineGUI.cpp"
    "include/Engine/UI/EngineMenuBar.h" "src/Engine/UI/EngineMenuBar.cpp"
    "include/Engine/UI/SceneWindow.h" "src/Engine/UI/SceneWindow.cpp"
    "include/Engine/UI/SceneListWindow.h" "src/Engine/UI/SceneListWindow.cpp"
    "include/Engine/UI/EditorSceneInteraction.h" "src/Engine/UI/EditorSceneInteraction.cpp"
    "include/Engine/UI/EntityWindow.h" "src/Engine/UI/EntityWindow.cpp"
    "include/Engine/UI/InputMapWindow.h" "src/Engine/UI/InputMapWindow.cpp"
    "include/Engine/UI/CodeCreationWindow.h" "src/Engine/UI/CodeCreationWindow.cpp"
    "include/Engine/UI/GameCodeMaintenance.h" "src/Engine/UI/GameCodeMaintenance.cpp"
    "include/Engine/UI/ComponentDeletionWindow.h" "src/Engine/UI/ComponentDeletionWindow.cpp"
    "include/Engine/UI/BuildGameWindow.h" "src/Engine/UI/BuildGameWindow.cpp"
    "include/Engine/UI/AudioWindow.h" "src/Engine/UI/AudioWindow.cpp"
    "include/Engine/UI/CutsceneWindow.h" "src/Engine/UI/CutsceneWindow.cpp"
    "include/Engine/UI/CameraWindow.h" "src/Engine/UI/CameraWindow.cpp"
    "include/Engine/UI/InstanceManager.h" "src/Engine/UI/InstanceManager.cpp"
    "include/Engine/UI/SpawnManagerWindow.h" "src/Engine/UI/SpawnManagerWindow.cpp"
    "include/Engine/UI/ParticleSystemWindow.h" "src/Engine/UI/ParticleSystemWindow.cpp"
    "include/Engine/UI/ShaderWindow.h" "src/Engine/UI/ShaderWindow.cpp"
    "include/Engine/UI/FileExplorerWindow.h" "src/Engine/UI/FileExplorerWindow.cpp"
    "include/Engine/UI/EntityStateMachineWindow.h"
    "src/Engine/UI/EntityStateMachineWindow.cpp"
    "include/Engine/UI/CameraPathCreator.h" "src/Engine/UI/CameraPathCreator.cpp"
    "include/Engine/UI/GameGUI.h" "src/Engine/UI/GameGUI.cpp"
    "include/Engine/UI/GameGUIManager.h" "src/Engine/UI/GameGUIManager.cpp"
    "include/Engine/UI/GameGUICreatorHelpers.h" "src/Engine/UI/GameGUICreatorHelpers.cpp"
    "include/Engine/UI/GameGUICreatorModel.h" "src/Engine/UI/GameGUICreatorModel.cpp"
    "include/Engine/UI/GameGUICreatorView.h" "src/Engine/UI/GameGUICreatorView.cpp"
    "include/Engine/UI/GameGUICreator.h" "src/Engine/UI/GameGUICreator.cpp"
    "src/Engine/UI/GameGUICreator_Persistence.cpp"
    "src/Engine/UI/GameGUICreator_WidgetOps.cpp"
    "src/Engine/UI/GameGUICreator_PopupCreate.cpp"
    "src/Engine/UI/GameGUICreator_PopupBinding.cpp"
    "src/Engine/UI/GameGUICreator_DetailsButton.cpp"
    "src/Engine/UI/GameGUICreator_DetailsPanel.cpp"
    "src/Engine/UI/GameGUICreator_DetailsImage.cpp"
    "src/Engine/UI/GameGUICreator_DetailsText.cpp"
    "include/Engine/Core/FrontEndManager.h" "src/Engine/Core/FrontEndManager.cpp"
    "include/Engine/Core/FileManager.h" "src/Engine/Core/FileManager.cpp"
    "include/Engine/Core/FileSystem.h" "src/Engine/Core/FileSystem.cpp"
    "include/Engine/Core/Scene.h" "src/Engine/Core/Scene.cpp"
    "include/Engine/Core/SceneManager.h" "src/Engine/Core/SceneManager.cpp"
    "include/Engine/Core/ProjectManager.h" "src/Engine/Core/ProjectManager.cpp"
    "include/Engine/Core/ProjectStateData.h"
    "include/Engine/Core/ProjectStateFormat.h" "src/Engine/Core/ProjectStateFormat.cpp"
    "include/Engine/Core/ProjectStateSerializer.h" "src/Engine/Core/ProjectStateSerializer.cpp"
    "include/Engine/Core/Animation.h" "src/Engine/Core/Animation.cpp"
    "include/Engine/Core/Animator.h" "src/Engine/Core/Animator.cpp"
    "include/Engine/Core/CutsceneAnimator.h" "src/Engine/Core/CutsceneAnimator.cpp"
    "include/Engine/Core/EntityStateMachine.h" "src/Engine/Core/EntityStateMachine.cpp"
    "include/Engine/Core/EntityMedia.h" "src/Engine/Core/EntityMedia.cpp"
    "include/Engine/Core/Hitbox.h" "src/Engine/Core/Hitbox.cpp"
    "include/Engine/Core/Controller.h" "src/Engine/Core/Controller.cpp"
    "include/Engine/Core/SpawnManager.h" "src/Engine/Core/SpawnManager.cpp"
    "include/Engine/Core/Component.h" "src/Engine/Core/Component.cpp"
    "include/Engine/Core/ComponentFactory.h" "src/Engine/Core/ComponentFactory.cpp"
    "include/Engine/Core/Entity.h" "src/Engine/Core/Entity.cpp"
    "include/Engine/Core/EntityRegistry.h" "src/Engine/Core/EntityRegistry.cpp"
    "include/Engine/Core/EventManager.h" "src/Engine/Core/EventManager.cpp"
    "include/Engine/Core/Window.h" "src/Engine/Core/Window.cpp"
    "include/Engine/Core/Input.h" "src/Engine/Core/Input.cpp"
    "include/Engine/Core/InputManager.h" "src/Engine/Core/InputManager.cpp"
	"include/Engine/Core/UIInputRouter.h" "src/Engine/Core/UIInputRouter.cpp"
    "include/Engine/Core/GameplayManager.h" "src/Engine/Core/GameplayManager.cpp"
    "include/Engine/Core/SimulationManager.h" "src/Engine/Core/SimulationManager.cpp"
    "include/Engine/Core/Root.h" "src/Engine/Core/Root.cpp"
    "include/Engine/Core/RenderManager.h" "src/Engine/Core/RenderManager.cpp"
    "include/Engine/Core/GraphicsDevice.h"
    "include/Engine/Core/Physics.h" "src/Engine/Core/Physics.cpp"
    "include/Engine/Core/PhysicsCollider.h"
    "include/Engine/Core/PhysicsWorld.h" "src/Engine/Core/PhysicsWorld.cpp"
    "include/Engine/Core/MathUtils.h" "src/Engine/Core/MathUtils.cpp"
    "include/Engine/Core/Audio.h" "src/Engine/Core/Audio.cpp"
    "src/Engine/miniaudio_impl.c"
    "include/Engine/Core/RenderCommand.h"
    "include/Engine/Core/FrameAllocator.h"
    "include/Engine/Core/FrameProfiler.h" "src/Engine/Core/FrameProfiler.cpp"
    "include/Engine/Core/GLHeaders.h"
    "include/Engine/Core/AquanactBuildSystem.h" "src/Engine/Core/AquanactBuildSystem.cpp"
    "include/Engine/Core/GameBuildSettings.h" "src/Engine/Core/GameBuildSettings.cpp"
)

if (AQUANACT_GRAPHICS_BACKEND STREQUAL "OpenGL")
    set(AQUANACT_GRAPHICS_BACKEND_SOURCES
        "include/Engine/Core/OpenGLGraphicsDevice.h" "src/Engine/Core/OpenGLGraphicsDevice.cpp"
        "include/Engine/Core/OpenGLGraphics.h" "src/Engine/Core/OpenGLGraphics.cpp"
    )
endif()

add_executable (AquanactEngine ${SOURCES} ${AQUANACT_GRAPHICS_BACKEND_SOURCES} "include/Engine/Core/LightingManager.h" "src/Engine/Core/LightingManager.cpp" "src/Engine/UI/GameGUICreator_DetailsProgressBar.cpp")
target_compile_definitions(AquanactEngine PRIVATE AQUANACT_EDITOR)
target_compile_definitions(AquanactEngine PRIVATE AQUANACT_GRAPHICS_BACKEND=${AQUANACT_GRAPHICS_BACKEND})
target_compile_definitions(AquanactEngine PRIVATE AQUANACT_SOURCE_ROOT="${CMAKE_SOURCE_DIR}")
target_compile_definitions(AquanactEngine PRIVATE
    AQUANACT_PROJECT_ROOT_PREFERENCE_FILE="${AQUANACT_PROJECT_ROOT_PREFERENCE_FILE}")
target_compile_definitions(AquanactEngine PRIVATE MYGUI_STATIC)
target_compile_definitions(AquanactEngine PRIVATE AQUANACT_VCPKG_TARGET_TRIPLET="${AQUANACT_VCPKG_TARGET_TRIPLET}")
target_compile_definitions(AquanactEngine PRIVATE AQUANACT_FREETYPE_LIBRARY="freetype")
target_compile_definitions(AquanactEngine PRIVATE AQUANACT_GAME_EXECUTABLE_NAME="${AQUANACT_GAME_EXECUTABLE_NAME}")
target_compile_features(AquanactEngine PRIVATE cxx_std_20)

if (EMSCRIPTEN)
    add_executable (AquanactGame ${SOURCES} ${AQUANACT_GRAPHICS_BACKEND_SOURCES} "include/Engine/Core/LightingManager.h" "src/Engine/Core/LightingManager.cpp" "src/Engine/UI/GameGUICreator_DetailsProgressBar.cpp")
elseif (WIN32)
    add_executable (AquanactGame WIN32 ${SOURCES} ${AQUANACT_GRAPHICS_BACKEND_SOURCES} "include/Engine/Core/LightingManager.h" "src/Engine/Core/LightingManager.cpp" "src/Engine/UI/GameGUICreator_DetailsProgressBar.cpp")
else()
    add_executable (AquanactGame ${SOURCES} ${AQUANACT_GRAPHICS_BACKEND_SOURCES} "include/Engine/Core/LightingManager.h" "src/Engine/Core/LightingManager.cpp" "src/Engine/UI/GameGUICreator_DetailsProgressBar.cpp")
endif()
target_compile_definitions(AquanactGame PRIVATE AQUANACT_GAME)
target_compile_definitions(AquanactGame PRIVATE AQUANACT_GRAPHICS_BACKEND=${AQUANACT_GRAPHICS_BACKEND})
target_compile_definitions(AquanactGame PRIVATE AQUANACT_SOURCE_ROOT="${CMAKE_SOURCE_DIR}")
target_compile_definitions(AquanactGame PRIVATE MYGUI_STATIC)
target_compile_definitions(AquanactGame PRIVATE AQUANACT_VCPKG_TARGET_TRIPLET="${AQUANACT_VCPKG_TARGET_TRIPLET}")
target_compile_definitions(AquanactGame PRIVATE AQUANACT_FREETYPE_LIBRARY="freetype")
target_compile_features(AquanactGame PRIVATE cxx_std_20)

# Use the same project folder name shown in the project picker for local games.
set(AQUANACT_TITLE_PROJECT_ROOT "${AQUANACT_PROJECT_ROOT}")
if (EMSCRIPTEN)
    if (NOT AQUANACT_WEB_PROJECT_FILE)
        set(AQUANACT_WEB_PROJECT_FILE "${AQUANACT_PROJECT_ROOT}/project.aqua")
    endif()
    get_filename_component(AQUANACT_TITLE_PROJECT_ROOT "${AQUANACT_WEB_PROJECT_FILE}" DIRECTORY)
endif()
get_filename_component(AQUANACT_GAME_TITLE "${AQUANACT_TITLE_PROJECT_ROOT}" NAME)
if (EMSCRIPTEN)
    set(AQUANACT_WEB_ICON "${CMAKE_SOURCE_DIR}/resources/bootImage/aquanact_app_icon_full.png")
    set(AQUANACT_WEB_SETTINGS "${AQUANACT_WEB_PROJECT_FILE}.build-settings")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${AQUANACT_WEB_SETTINGS}")
    if (EXISTS "${AQUANACT_WEB_SETTINGS}")
        file(READ "${AQUANACT_WEB_SETTINGS}" buildSettings)
        string(REGEX MATCH "(^|\n)name=([^\r\n]*)" titleLine "${buildSettings}")
        string(STRIP "${CMAKE_MATCH_2}" customTitle)
        if (NOT customTitle STREQUAL "")
            set(AQUANACT_GAME_TITLE "${customTitle}")
        endif()
        string(REGEX MATCH "(^|\n)icon=([^\r\n]*)" iconLine "${buildSettings}")
        set(customIcon "${CMAKE_MATCH_2}")
        if (NOT customIcon STREQUAL "")
            set(assetsRoot "${AQUANACT_TITLE_PROJECT_ROOT}/assets")
            get_filename_component(assetsRoot "${assetsRoot}" REALPATH)
            get_filename_component(iconPath "${assetsRoot}/${customIcon}" REALPATH)
            file(RELATIVE_PATH relativeIcon "${assetsRoot}" "${iconPath}")
            if (IS_ABSOLUTE "${customIcon}" OR IS_ABSOLUTE "${relativeIcon}"
                OR relativeIcon MATCHES "^\\.\\.(/|$)" OR NOT EXISTS "${iconPath}"
                OR IS_DIRECTORY "${iconPath}" OR NOT iconPath MATCHES "\\.(png|PNG)$")
                message(FATAL_ERROR "Choose a PNG game icon from the project's assets folder.")
            endif()
            file(READ "${iconPath}" pngSignature LIMIT 8 HEX)
            if (NOT pngSignature STREQUAL "89504e470d0a1a0a")
                message(FATAL_ERROR "The configured game icon is not a PNG.")
            endif()
            set(AQUANACT_WEB_ICON "${iconPath}")
        endif()
    endif()
endif()
file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/game-title.txt" CONTENT "${AQUANACT_GAME_TITLE}\n")

# Keep the packaged runtime executable in the same configuration as the
# editor. Build Game packages the executable beside AquanactEngine, so the
# editor target must refresh AquanactGame whenever it is rebuilt.
add_dependencies(AquanactEngine AquanactGame)

if (WIN32 AND NOT EMSCRIPTEN)
    enable_language(RC)
    set(AQUANACT_APP_ICON "${CMAKE_CURRENT_SOURCE_DIR}/resources/bootImage/aquanact_app_icon_full.ico")
    set(AQUANACT_ICON_RESOURCE "${CMAKE_CURRENT_BINARY_DIR}/AquanactIcon.rc")
    configure_file(src/Engine/Core/AquanactIcon.rc.in "${AQUANACT_ICON_RESOURCE}" @ONLY)
    set_source_files_properties("${AQUANACT_ICON_RESOURCE}" PROPERTIES OBJECT_DEPENDS "${AQUANACT_APP_ICON}")
    target_sources(AquanactEngine PRIVATE "${AQUANACT_ICON_RESOURCE}")
    target_sources(AquanactGame PRIVATE "${AQUANACT_ICON_RESOURCE}")
elseif (APPLE)
    enable_language(OBJCXX)
    find_library(AQUANACT_APPKIT AppKit REQUIRED)
    target_sources(AquanactEngine PRIVATE
        src/Engine/Core/WindowIconMac.mm
        src/Engine/Core/FolderPickerMac.mm)
    target_sources(AquanactGame PRIVATE
        src/Engine/Core/WindowIconMac.mm
        src/Engine/Core/FolderPickerMac.mm)
    target_link_libraries(AquanactEngine PRIVATE "${AQUANACT_APPKIT}")
    target_link_libraries(AquanactGame PRIVATE "${AQUANACT_APPKIT}")
endif()

if (EMSCRIPTEN)
    target_compile_definitions(AquanactGame PRIVATE AQUANACT_WEB)
    # Startup and asset loading use try/catch to recover from optional resource
    # failures. Emscripten disables exception catching by default, which turns
    # those recoverable errors into an unconditional browser abort.
    target_compile_options(AquanactGame PRIVATE -fexceptions)
    if (NOT AQUANACT_WEB_ASSET_ROOT)
        set(AQUANACT_WEB_ASSET_ROOT "${AQUANACT_PROJECT_ROOT}/assets")
    endif()
    string(REPLACE "&" "&amp;" AQUANACT_WEB_TITLE "${AQUANACT_GAME_TITLE}")
    string(REPLACE "<" "&lt;" AQUANACT_WEB_TITLE "${AQUANACT_WEB_TITLE}")
    string(REPLACE ">" "&gt;" AQUANACT_WEB_TITLE "${AQUANACT_WEB_TITLE}")
    set(AQUANACT_WEB_SHELL "${CMAKE_BINARY_DIR}/aquanact-web-shell.html")
    configure_file("${CMAKE_SOURCE_DIR}/scripts/web_shell.html" "${AQUANACT_WEB_SHELL}" @ONLY)
    set_property(TARGET AquanactGame APPEND PROPERTY LINK_DEPENDS "${AQUANACT_WEB_SHELL}")
    configure_file("${AQUANACT_WEB_ICON}" "${CMAKE_BINARY_DIR}/aquanact-icon.png" COPYONLY)
    configure_file("${CMAKE_SOURCE_DIR}/resources/bootImage/aquanact_boot_hologram_experimental.png"
        "${CMAKE_BINARY_DIR}/aquanact-boot.png" COPYONLY)
    target_link_options(AquanactGame PRIVATE
        "-fexceptions"
        "-sUSE_GLFW=3"
        "-sMAX_WEBGL_VERSION=2"
		"-sEXPORTED_RUNTIME_METHODS=HEAPF32"
        "--shell-file=${AQUANACT_WEB_SHELL}"
		"-sFULL_ES3=1"
		"-sASSERTIONS=2"
        "-sALLOW_MEMORY_GROWTH=1"
		# This build-tree folder combines engine resources with the MyGUI media
		# copied by the target's resource-sync dependencies.
		"--preload-file=${CMAKE_BINARY_DIR}/resources@/resources"
		"--preload-file=${CMAKE_SOURCE_DIR}/shaders@/shaders"
		"--preload-file=${CMAKE_SOURCE_DIR}/spritesheets@/spritesheets"
		"--preload-file=${AQUANACT_WEB_PROJECT_FILE}@/project.aqua"
        "--preload-file=${CMAKE_BINARY_DIR}/game-title.txt@/game-title.txt"
        "--preload-file=${AQUANACT_WEB_ASSET_ROOT}@/assets"
    )
    set_target_properties(AquanactGame PROPERTIES SUFFIX ".html")
endif()

add_executable (AquanactBuildTool
    "src/Engine/Core/BuildToolMain.cpp"
    "include/Engine/Core/AquanactBuildSystem.h" "src/Engine/Core/AquanactBuildSystem.cpp"
    "include/Engine/Core/GameBuildSettings.h" "src/Engine/Core/GameBuildSettings.cpp")
target_compile_definitions(AquanactBuildTool PRIVATE AQUANACT_SOURCE_ROOT="${CMAKE_SOURCE_DIR}")
target_compile_definitions(AquanactBuildTool PRIVATE "AQUANACT_DEFAULT_GAME_EXECUTABLE_PATH=\"$<TARGET_FILE:AquanactGame>\"")
add_dependencies(AquanactBuildTool AquanactGame)

if (MSVC)
    target_link_options(AquanactEngine PRIVATE
        "/LIBPATH:C:/Program Files/Microsoft Visual Studio/18/Community/VC/Tools/MSVC/14.51.36231/lib/x64"
        "/LIBPATH:C:/Program Files/Microsoft Visual Studio/18/Community/VC/Tools/MSVC/14.51.36231/ATLMFC/lib/x64"
        "/LIBPATH:C:/Program Files (x86)/Windows Kits/10/Lib/10.0.26100.0/ucrt/x64"
        "/LIBPATH:C:/Program Files (x86)/Windows Kits/10/Lib/10.0.26100.0/um/x64"
    )
    target_link_options(AquanactGame PRIVATE
        "/LIBPATH:C:/Program Files/Microsoft Visual Studio/18/Community/VC/Tools/MSVC/14.51.36231/lib/x64"
        "/LIBPATH:C:/Program Files/Microsoft Visual Studio/18/Community/VC/Tools/MSVC/14.51.36231/ATLMFC/lib/x64"
        "/LIBPATH:C:/Program Files (x86)/Windows Kits/10/Lib/10.0.26100.0/ucrt/x64"
        "/LIBPATH:C:/Program Files (x86)/Windows Kits/10/Lib/10.0.26100.0/um/x64"
    )
    target_link_options(AquanactBuildTool PRIVATE
        "/LIBPATH:C:/Program Files/Microsoft Visual Studio/18/Community/VC/Tools/MSVC/14.51.36231/lib/x64"
        "/LIBPATH:C:/Program Files/Microsoft Visual Studio/18/Community/VC/Tools/MSVC/14.51.36231/ATLMFC/lib/x64"
        "/LIBPATH:C:/Program Files (x86)/Windows Kits/10/Lib/10.0.26100.0/ucrt/x64"
        "/LIBPATH:C:/Program Files (x86)/Windows Kits/10/Lib/10.0.26100.0/um/x64"
    )
endif()

if (WIN32 AND NOT EMSCRIPTEN)
    target_link_libraries(AquanactEngine PRIVATE Psapi)
    target_link_libraries(AquanactGame PRIVATE Psapi)
endif()

if (NOT EMSCRIPTEN)
    find_package(glfw3 CONFIG REQUIRED)
    target_link_libraries(AquanactEngine PRIVATE glfw)
    target_link_libraries(AquanactGame PRIVATE glfw)
endif()

find_package(assimp CONFIG REQUIRED)
target_link_libraries(AquanactEngine PRIVATE assimp::assimp)
target_link_libraries(AquanactGame PRIVATE assimp::assimp)

find_package(glm CONFIG REQUIRED)
target_link_libraries(AquanactEngine PRIVATE glm::glm)
target_link_libraries(AquanactGame PRIVATE glm::glm)

find_package(glad CONFIG REQUIRED)
target_link_libraries(AquanactEngine PRIVATE glad::glad)
target_link_libraries(AquanactGame PRIVATE glad::glad)

if (NOT EMSCRIPTEN)
    find_package(OpenGL REQUIRED)
    target_link_libraries(AquanactEngine PRIVATE OpenGL::GL)
    target_link_libraries(AquanactGame PRIVATE OpenGL::GL)
endif()

find_package(imgui CONFIG REQUIRED)
target_link_libraries(AquanactEngine PRIVATE imgui::imgui)
target_link_libraries(AquanactGame PRIVATE imgui::imgui)

find_package(imguizmo CONFIG REQUIRED)
target_link_libraries(AquanactEngine PRIVATE imguizmo::imguizmo)

# MyGUI's vcpkg package did not provide a simple CONFIG target in this setup, so we
# locate the headers and libraries explicitly and choose the debug or release variant
# ourselves.
find_path(MYGUI_INCLUDE_DIR
    NAMES MyGUI.h
    PATH_SUFFIXES MyGUI
    REQUIRED
)
get_filename_component(MYGUI_INCLUDE_DIR "${MYGUI_INCLUDE_DIR}" DIRECTORY)

if (VCPKG_INSTALLED_DIR AND VCPKG_TARGET_TRIPLET)
    set(_AQUANACT_VCPKG_MYGUI_DEBUG_LIB_DIR
        "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/debug/lib")
    set(_AQUANACT_VCPKG_MYGUI_RELEASE_LIB_DIR
        "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/lib")
    find_library(AQUANACT_MYGUI_ENGINE_LIBRARY_DEBUG
        NAMES MyGUIEngineStatic_d MyGUIEngineStatic
        PATHS "${_AQUANACT_VCPKG_MYGUI_DEBUG_LIB_DIR}"
        NO_DEFAULT_PATH REQUIRED)
    find_library(AQUANACT_MYGUI_ENGINE_LIBRARY_RELEASE
        NAMES MyGUIEngineStatic
        PATHS "${_AQUANACT_VCPKG_MYGUI_RELEASE_LIB_DIR}"
        NO_DEFAULT_PATH REQUIRED)
    find_library(AQUANACT_MYGUI_OPENGL_LIBRARY_DEBUG
        NAMES MyGUI.OpenGLESPlatform_d MyGUI.OpenGLESPlatform MyGUI.OpenGLPlatform_d MyGUI.OpenGLPlatform
        PATHS "${_AQUANACT_VCPKG_MYGUI_DEBUG_LIB_DIR}"
        NO_DEFAULT_PATH REQUIRED)
    find_library(AQUANACT_MYGUI_OPENGL_LIBRARY_RELEASE
        NAMES MyGUI.OpenGLESPlatform MyGUI.OpenGLPlatform
        PATHS "${_AQUANACT_VCPKG_MYGUI_RELEASE_LIB_DIR}"
        NO_DEFAULT_PATH REQUIRED)
else()
    find_library(AQUANACT_MYGUI_ENGINE_LIBRARY_DEBUG NAMES MyGUIEngineStatic_d MyGUIEngineStatic REQUIRED)
    find_library(AQUANACT_MYGUI_ENGINE_LIBRARY_RELEASE NAMES MyGUIEngineStatic REQUIRED)
    find_library(AQUANACT_MYGUI_OPENGL_LIBRARY_DEBUG NAMES MyGUI.OpenGLPlatform_d MyGUI.OpenGLPlatform REQUIRED)
    find_library(AQUANACT_MYGUI_OPENGL_LIBRARY_RELEASE NAMES MyGUI.OpenGLPlatform REQUIRED)
endif()

target_compile_definitions(AquanactEngine PRIVATE AQUANACT_MYGUI_ENGINE_LIBRARY="${AQUANACT_MYGUI_ENGINE_LIBRARY_DEBUG}")
target_compile_definitions(AquanactEngine PRIVATE AQUANACT_MYGUI_OPENGL_LIBRARY="${AQUANACT_MYGUI_OPENGL_LIBRARY_DEBUG}")
target_compile_definitions(AquanactGame PRIVATE AQUANACT_MYGUI_ENGINE_LIBRARY="${AQUANACT_MYGUI_ENGINE_LIBRARY_DEBUG}")
target_compile_definitions(AquanactGame PRIVATE AQUANACT_MYGUI_OPENGL_LIBRARY="${AQUANACT_MYGUI_OPENGL_LIBRARY_DEBUG}")

find_package(Freetype CONFIG REQUIRED)

set(AQUANACT_MYGUI_SOURCE_MEDIA_DIR "${CMAKE_SOURCE_DIR}/external/mygui-upstream/Media/MyGUI_Media")
if (AQUANACT_MYGUI_MEDIA_DIR)
    set(AQUANACT_MYGUI_MEDIA_DIR "${AQUANACT_MYGUI_MEDIA_DIR}" CACHE PATH "MyGUI runtime media directory")
elseif (EXISTS "${AQUANACT_MYGUI_SOURCE_MEDIA_DIR}")
    set(AQUANACT_MYGUI_MEDIA_DIR "${AQUANACT_MYGUI_SOURCE_MEDIA_DIR}" CACHE PATH "MyGUI runtime media directory")
else()
    set(AQUANACT_MYGUI_MEDIA_DIR
        "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/mygui/Media/MyGUI_Media"
        CACHE PATH "MyGUI runtime media directory")
endif()
if (NOT IS_DIRECTORY "${AQUANACT_MYGUI_MEDIA_DIR}")
    message(FATAL_ERROR "MyGUI runtime media directory not found: ${AQUANACT_MYGUI_MEDIA_DIR}")
endif()

target_compile_definitions(AquanactEngine PRIVATE AQUANACT_MYGUI_MEDIA_DIR="${AQUANACT_MYGUI_MEDIA_DIR}")
target_compile_definitions(AquanactGame PRIVATE AQUANACT_MYGUI_MEDIA_DIR="${AQUANACT_MYGUI_MEDIA_DIR}")
target_compile_definitions(AquanactBuildTool PRIVATE AQUANACT_MYGUI_MEDIA_DIR="${AQUANACT_MYGUI_MEDIA_DIR}")

target_include_directories(AquanactEngine PRIVATE ${MYGUI_INCLUDE_DIR})
target_include_directories(AquanactGame PRIVATE ${MYGUI_INCLUDE_DIR})
target_include_directories(AquanactBuildTool PRIVATE ${MYGUI_INCLUDE_DIR})
target_link_libraries(AquanactEngine PRIVATE
    debug ${AQUANACT_MYGUI_ENGINE_LIBRARY_DEBUG} optimized ${AQUANACT_MYGUI_ENGINE_LIBRARY_RELEASE}
    debug ${AQUANACT_MYGUI_OPENGL_LIBRARY_DEBUG} optimized ${AQUANACT_MYGUI_OPENGL_LIBRARY_RELEASE}
    Freetype::Freetype
)
target_link_libraries(AquanactGame PRIVATE
    debug ${AQUANACT_MYGUI_ENGINE_LIBRARY_DEBUG} optimized ${AQUANACT_MYGUI_ENGINE_LIBRARY_RELEASE}
    debug ${AQUANACT_MYGUI_OPENGL_LIBRARY_DEBUG} optimized ${AQUANACT_MYGUI_OPENGL_LIBRARY_RELEASE}
    Freetype::Freetype
)

add_executable(AquanactUIInputRouterTests
    "tests/UIInputRouterTests.cpp"
    "include/Engine/Core/UIInputRouter.h" "src/Engine/Core/UIInputRouter.cpp"
)
target_compile_features(AquanactUIInputRouterTests PRIVATE cxx_std_20)
target_include_directories(AquanactUIInputRouterTests PRIVATE "./include" ${MYGUI_INCLUDE_DIR})
target_link_libraries(AquanactUIInputRouterTests PRIVATE imgui::imgui)
if (MSVC)
    target_link_options(AquanactUIInputRouterTests PRIVATE
        "/LIBPATH:C:/Program Files/Microsoft Visual Studio/18/Community/VC/Tools/MSVC/14.51.36231/lib/x64"
        "/LIBPATH:C:/Program Files (x86)/Windows Kits/10/Lib/10.0.26100.0/um/x64"
        "/LIBPATH:C:/Program Files (x86)/Windows Kits/10/Lib/10.0.26100.0/ucrt/x64"
    )
endif()
add_test(NAME AquanactUIInputRouterTests COMMAND AquanactUIInputRouterTests)

add_executable(AquanactGameGUIAssetTests
    "tests/GameGUIAssetTests.cpp"
    "include/Engine/UI/GameGUIAsset.h"
    "include/Engine/UI/GameGUIAssetUtils.h" "src/Engine/UI/GameGUIAssetUtils.cpp"
)
target_compile_features(AquanactGameGUIAssetTests PRIVATE cxx_std_20)
target_include_directories(AquanactGameGUIAssetTests PRIVATE "./include")
target_link_libraries(AquanactGameGUIAssetTests PRIVATE glm::glm)
if (MSVC)
    target_link_options(AquanactGameGUIAssetTests PRIVATE
        "/LIBPATH:C:/Program Files/Microsoft Visual Studio/18/Community/VC/Tools/MSVC/14.51.36231/lib/x64"
        "/LIBPATH:C:/Program Files (x86)/Windows Kits/10/Lib/10.0.26100.0/um/x64"
        "/LIBPATH:C:/Program Files (x86)/Windows Kits/10/Lib/10.0.26100.0/ucrt/x64"
    )
endif()
add_test(NAME AquanactGameGUIAssetTests COMMAND AquanactGameGUIAssetTests)

target_include_directories(AquanactEngine PUBLIC "./include")
target_include_directories(AquanactGame PUBLIC "./include")
target_include_directories(AquanactBuildTool PUBLIC "./include")
target_include_directories(AquanactEngine PRIVATE "${CMAKE_SOURCE_DIR}/external/miniaudio")
target_include_directories(AquanactGame PRIVATE "${CMAKE_SOURCE_DIR}/external/miniaudio")

if (AQUANACT_ENABLE_GAMEPLAY)
    add_library(AquanactGameplay STATIC "src/Engine/Gameplay/Health.cpp")
    target_include_directories(AquanactGameplay PRIVATE "${CMAKE_SOURCE_DIR}/include")
    target_link_libraries(AquanactGameplay PRIVATE glm::glm)
endif()

# Compile project code separately for the editor and game compile definitions.
foreach(host AquanactEngine AquanactGame)
    add_library(${host}Project STATIC ${GAME_SOURCES} "${AQUANACT_GAME_COMPONENT_REGISTRY_SOURCE}")
    get_target_property(hostDefinitions ${host} COMPILE_DEFINITIONS)
    get_target_property(hostOptions ${host} COMPILE_OPTIONS)
    if (hostOptions)
        target_compile_options(${host}Project PRIVATE ${hostOptions})
    endif()
    get_target_property(hostLibraries ${host} LINK_LIBRARIES)
    target_compile_definitions(${host}Project PRIVATE ${hostDefinitions})
    target_include_directories(${host}Project PRIVATE
        "${CMAKE_SOURCE_DIR}/include" "${AQUANACT_PROJECT_ROOT}/include"
        "${CMAKE_SOURCE_DIR}/external/miniaudio" ${MYGUI_INCLUDE_DIR})
    target_link_libraries(${host}Project PRIVATE ${hostLibraries})
    target_link_libraries(${host} PRIVATE ${host}Project)
    if (AQUANACT_ENABLE_GAMEPLAY)
        target_link_libraries(${host}Project PRIVATE AquanactGameplay)
    endif()
endforeach()

if (NOT EMSCRIPTEN)
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/built-project-root.txt"
        CONTENT "${AQUANACT_PROJECT_ROOT}\n")
    set_property(TARGET AquanactGame APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/built-project-root.txt")
    add_custom_command(TARGET AquanactGame POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${CMAKE_CURRENT_BINARY_DIR}/built-project-root.txt"
            "$<TARGET_FILE:AquanactGame>.project-root")
endif()

target_compile_features(AquanactBuildTool PRIVATE cxx_std_20)

set_target_properties(AquanactEngine
        PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY_DEBUG ${CMAKE_CURRENT_BINARY_DIR})
set_target_properties(AquanactGame
        PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY_DEBUG ${CMAKE_CURRENT_BINARY_DIR})

# Copy shaders and assets to the build output directory
add_custom_target(copyshaders
        COMMAND ${CMAKE_COMMAND} -E rm -rf ${CMAKE_BINARY_DIR}/shaders
        COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/shaders ${CMAKE_BINARY_DIR}/shaders
        COMMENT "syncing ${CMAKE_SOURCE_DIR}/shaders to ${CMAKE_BINARY_DIR}/shaders"
        WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
)
add_custom_target(copymodels
        COMMAND ${CMAKE_COMMAND} -E rm -rf ${CMAKE_BINARY_DIR}/resources
        COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/resources ${CMAKE_BINARY_DIR}/resources
        COMMENT "syncing engine resources"
        WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
)
add_custom_target(copyspritesheets
        COMMAND ${CMAKE_COMMAND} -E rm -rf ${CMAKE_BINARY_DIR}/spritesheets
        COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/spritesheets ${CMAKE_BINARY_DIR}/spritesheets
        COMMENT "syncing particle sprite sheets"
        WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
)
add_custom_target(copymygui
        # Keep media beside the editor executable and under resources/ for the
        # packaged-game layout. Both targets share this copy step.
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${AQUANACT_MYGUI_MEDIA_DIR}" "${CMAKE_BINARY_DIR}"
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${AQUANACT_MYGUI_MEDIA_DIR}" "${CMAKE_BINARY_DIR}/resources"
        COMMENT "syncing MyGUI media to ${CMAKE_BINARY_DIR}"
        WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
)
add_dependencies(copymygui copymodels)
add_dependencies(AquanactEngine copyshaders copymodels copyspritesheets)
add_dependencies(AquanactEngine copymygui)
add_dependencies(AquanactGame copyshaders copymodels copymygui copyspritesheets)




