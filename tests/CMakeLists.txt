set(TUXAPE_TEST_ROMS ${CMAKE_CURRENT_SOURCE_DIR}/roms)

add_executable(z80_cpm z80_cpm.cpp)
target_link_libraries(z80_cpm PRIVATE tuxape_core)

# The exercisers are downloaded by tests/fetch-test-roms.sh; tests whose
# program is missing are simply not registered.
foreach(program prelim zexdoc zexall)
    if(EXISTS ${TUXAPE_TEST_ROMS}/${program}.com)
        add_test(NAME z80_${program} COMMAND z80_cpm ${TUXAPE_TEST_ROMS}/${program}.com)
        set_tests_properties(z80_${program} PROPERTIES TIMEOUT 600)
    endif()
endforeach()

add_executable(z80_interrupts z80_interrupts.cpp)
target_link_libraries(z80_interrupts PRIVATE tuxape_core)
add_test(NAME z80_interrupts COMMAND z80_interrupts)

add_executable(cpc_timing cpc_timing.cpp)
target_link_libraries(cpc_timing PRIVATE tuxape_core)
add_test(NAME cpc_timing COMMAND cpc_timing)

# Hardware test programs checked on real machines (tests/fetch-test-roms.sh
# --acid). The CRTC one needs over an hour of emulated time, so it runs as a
# separate test labelled "slow": skip it with  ctest -LE slow
add_executable(acid_tests acid_tests.cpp)
target_link_libraries(acid_tests PRIVATE tuxape_core)
add_test(NAME acid COMMAND acid_tests ${TUXAPE_TEST_ROMS}/acid psg cpu inout itest cpctest ppi)
add_test(NAME acid_crtc COMMAND acid_tests ${TUXAPE_TEST_ROMS}/acid crtctest)
add_test(NAME acid_plus COMMAND acid_tests ${TUXAPE_TEST_ROMS}/acid asiclock asicrom asicppi dmatest pritest asicfloat)
add_test(NAME acid_asic COMMAND acid_tests ${TUXAPE_TEST_ROMS}/acid asictest)
set_tests_properties(acid acid_crtc acid_plus acid_asic PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 1800)
set_tests_properties(acid_crtc acid_asic PROPERTIES LABELS slow)

add_executable(csl csl.cpp)
target_link_libraries(csl PRIVATE tuxape_core)
add_test(NAME csl COMMAND csl)

add_executable(video_timing video_timing.cpp)
target_link_libraries(video_timing PRIVATE tuxape_core)
add_test(NAME video_timing COMMAND video_timing)

add_executable(monitor monitor.cpp)
target_link_libraries(monitor PRIVATE tuxape_core)
add_test(NAME monitor COMMAND monitor)

add_executable(crtc0 crtc0.cpp)
target_link_libraries(crtc0 PRIVATE tuxape_core)
add_test(NAME crtc0 COMMAND crtc0)

add_executable(crtc_interlace crtc_interlace.cpp)
target_link_libraries(crtc_interlace PRIVATE tuxape_core)
add_test(NAME crtc_interlace COMMAND crtc_interlace)

add_executable(crtc1 crtc1.cpp)
target_link_libraries(crtc1 PRIVATE tuxape_core)
add_test(NAME crtc1 COMMAND crtc1)

add_executable(crtc2 crtc2.cpp)
target_link_libraries(crtc2 PRIVATE tuxape_core)
add_test(NAME crtc2 COMMAND crtc2)

add_executable(crtc3 crtc3.cpp)
target_link_libraries(crtc3 PRIVATE tuxape_core)
add_test(NAME crtc3 COMMAND crtc3)

add_executable(snapshot snapshot.cpp)
target_link_libraries(snapshot PRIVATE tuxape_core)
add_test(NAME snapshot COMMAND snapshot ${CMAKE_CURRENT_SOURCE_DIR}/roms/acid/snapshot)

add_executable(cpc_boot cpc_boot.cpp)
target_link_libraries(cpc_boot PRIVATE tuxape_core)
add_test(NAME cpc_boot COMMAND cpc_boot)

# Auto Type on the CPCs of other languages, with the user's firmwares.
add_executable(autotype_languages autotype_languages.cpp)
target_link_libraries(autotype_languages PRIVATE tuxape_core)
add_test(NAME autotype_languages COMMAND autotype_languages)
set_tests_properties(autotype_languages PROPERTIES SKIP_RETURN_CODE 77)
set_tests_properties(cpc_boot PROPERTIES SKIP_RETURN_CODE 77)

add_executable(core_speed core_speed.cpp)
target_link_libraries(core_speed PRIVATE tuxape_core)
add_test(NAME core_speed COMMAND core_speed)
set_tests_properties(core_speed PROPERTIES SKIP_RETURN_CODE 77)

add_executable(dmp2000 dmp2000.cpp)
target_link_libraries(dmp2000 PRIVATE tuxape_core)
add_test(NAME dmp2000 COMMAND dmp2000)
set_tests_properties(dmp2000 PROPERTIES SKIP_RETURN_CODE 77)

add_executable(machine_setup machine_setup.cpp)
target_link_libraries(machine_setup PRIVATE tuxape_core)
add_test(NAME machine_setup COMMAND machine_setup)
set_tests_properties(machine_setup PROPERTIES SKIP_RETURN_CODE 77)

add_executable(disc_amsdos disc_amsdos.cpp)
target_link_libraries(disc_amsdos PRIVATE tuxape_core)
add_test(NAME disc_amsdos COMMAND disc_amsdos)
set_tests_properties(disc_amsdos PROPERTIES SKIP_RETURN_CODE 77)

add_executable(zip zip.cpp)
target_link_libraries(zip PRIVATE tuxape_core)
add_test(NAME zip COMMAND zip)

add_executable(session session.cpp)
target_link_libraries(session PRIVATE tuxape_core)
add_test(NAME session COMMAND session)
set_tests_properties(session PROPERTIES SKIP_RETURN_CODE 77)

add_executable(winape_session winape_session.cpp)
target_link_libraries(winape_session PRIVATE tuxape_core)
add_test(NAME winape_session COMMAND winape_session)
set_tests_properties(winape_session PROPERTIES SKIP_RETURN_CODE 77)

add_executable(recording recording.cpp)
target_link_libraries(recording PRIVATE tuxape_core)
add_test(NAME recording COMMAND recording)

add_executable(assembler assembler.cpp)
target_link_libraries(assembler PRIVATE tuxape_core)
add_test(NAME assembler COMMAND assembler)

add_executable(devices devices.cpp)
target_link_libraries(devices PRIVATE tuxape_core)
add_test(NAME devices COMMAND devices)
set_tests_properties(devices PROPERTIES SKIP_RETURN_CODE 77)

add_executable(condition condition.cpp)
target_link_libraries(condition PRIVATE tuxape_core)
add_test(NAME condition COMMAND condition)

add_executable(disasm disasm.cpp)
target_link_libraries(disasm PRIVATE tuxape_core)
add_test(NAME disasm COMMAND disasm)

add_executable(symbols symbols.cpp)
target_link_libraries(symbols PRIVATE tuxape_core)
add_test(NAME symbols COMMAND symbols)

add_executable(plus plus.cpp)
target_link_libraries(plus PRIVATE tuxape_core)
add_test(NAME plus COMMAND plus)

add_executable(tape tape.cpp)
target_link_libraries(tape PRIVATE tuxape_core)
add_test(NAME tape COMMAND tape)
set_tests_properties(tape PROPERTIES SKIP_RETURN_CODE 77)

add_executable(multiface multiface.cpp)
target_link_libraries(multiface PRIVATE tuxape_core)
# The Multiface's ROM image, if the user keeps one in the "roms" folder.
target_compile_definitions(multiface PRIVATE TUXAPE_USER_ROMS="${PROJECT_SOURCE_DIR}/roms")
add_test(NAME multiface COMMAND multiface)

# The X-MEM card. Its own disc, which is not TuxAPE's to give out, is run
# too when it is there (tests/roms/xmem/xmem_side-A.dsk).
# The X-MASS card's IDE disc.
add_executable(ide ide.cpp)
target_link_libraries(ide PRIVATE tuxape_core)
add_test(NAME ide COMMAND ide)

add_executable(c4cpc c4cpc.cpp)
target_link_libraries(c4cpc PRIVATE tuxape_core)
add_test(NAME c4cpc COMMAND c4cpc ${TUXAPE_TEST_ROMS})
set_tests_properties(c4cpc PROPERTIES SKIP_RETURN_CODE 77)

add_executable(gotek gotek.cpp)
target_link_libraries(gotek PRIVATE tuxape_core)
add_test(NAME gotek COMMAND gotek ${TUXAPE_TEST_ROMS})
set_tests_properties(gotek PROPERTIES SKIP_RETURN_CODE 77)

add_executable(disc_hfe disc_hfe.cpp)
target_link_libraries(disc_hfe PRIVATE tuxape_core)
add_test(NAME disc_hfe COMMAND disc_hfe ${TUXAPE_TEST_ROMS})

# The Dandanator mini cartridge.
add_executable(dandanator dandanator.cpp)
target_link_libraries(dandanator PRIVATE tuxape_core)
add_test(NAME dandanator COMMAND dandanator)

add_executable(xmem xmem.cpp)
target_link_libraries(xmem PRIVATE tuxape_core)
add_test(NAME xmem COMMAND xmem ${TUXAPE_TEST_ROMS})

add_executable(discfiles discfiles.cpp)
target_link_libraries(discfiles PRIVATE tuxape_core)
add_test(NAME discfiles COMMAND discfiles)

add_executable(fdc_unit fdc_unit.cpp)
target_link_libraries(fdc_unit PRIVATE tuxape_core)
add_test(NAME fdc_unit COMMAND fdc_unit)

add_executable(psg_sound psg_sound.cpp)
target_link_libraries(psg_sound PRIVATE tuxape_core)
add_test(NAME psg_sound COMMAND psg_sound)

add_executable(inifile inifile.cpp)
target_link_libraries(inifile PRIVATE tuxape_core)
target_compile_definitions(inifile PRIVATE TUXAPE_WINAPE_DIR="${PROJECT_SOURCE_DIR}/reference/WinAPE20B2")
add_test(NAME inifile COMMAND inifile)

add_executable(keymap keymap.cpp)
target_link_libraries(keymap PRIVATE tuxape_core)
target_compile_definitions(keymap PRIVATE TUXAPE_WINAPE_DIR="${PROJECT_SOURCE_DIR}/reference/WinAPE20B2")
add_test(NAME keymap COMMAND keymap)

add_executable(z80_sst z80_sst.cpp)
target_link_libraries(z80_sst PRIVATE tuxape_core)
if(EXISTS ${TUXAPE_TEST_ROMS}/sst)
    add_test(NAME z80_single_step COMMAND z80_sst ${TUXAPE_TEST_ROMS}/sst)
    set_tests_properties(z80_single_step PROPERTIES TIMEOUT 1200)
endif()

if(TUXAPE_BUILD_APP)
    find_package(Qt6 REQUIRED COMPONENTS Test Widgets)
    # The keyboard heard (no window).
    add_executable(keyboard_sound keyboard_sound.cpp)
    target_link_libraries(keyboard_sound PRIVATE tuxape_app)
    add_test(NAME keyboard_sound COMMAND keyboard_sound)
    # The user's folder, filled when TuxAPE is installed and not at each start.
    add_executable(user_folder user_folder.cpp)
    target_link_libraries(user_folder PRIVATE tuxape_app)
    add_test(NAME user_folder COMMAND user_folder)
    foreach(test gui_smoke gui_discs gui_sound gui_snapshot gui_setup gui_tools gui_library gui_tape gui_plus gui_debugger gui_session gui_disceditor gui_assembler gui_registers gui_breakpoints gui_memtools gui_graphics gui_crt gui_multiface gui_theme gui_plugins gui_language gui_filedialogs gui_printer gui_keys gui_fdc gui_gotek gui_c4cpc)
        add_executable(${test} ${test}.cpp)
        target_link_libraries(${test} PRIVATE tuxape_app Qt6::Test)
        add_test(NAME ${test} COMMAND ${test})
        # A configuration folder of the test's own: what Qt's file windows
        # keep (the folders last seen) goes there, not to the user's.
        set_tests_properties(${test} PROPERTIES
            SKIP_RETURN_CODE 77
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen;XDG_CONFIG_HOME=${CMAKE_CURRENT_BINARY_DIR}/config/${test}")
    endforeach()
    target_compile_definitions(gui_setup PRIVATE
        TUXAPE_WINAPE_DIR="${PROJECT_SOURCE_DIR}/reference/WinAPE20B2")

    # The model plugin of sdk/template, built and tested as an author builds
    # it, against this sdk/: the example given to others stays a right one.
    add_test(NAME sdk_template
        COMMAND ${CMAKE_CTEST_COMMAND}
            --build-and-test "${PROJECT_SOURCE_DIR}/sdk/template" "${CMAKE_BINARY_DIR}/sdk-template"
            --build-generator "${CMAKE_GENERATOR}"
            --build-options "-DTUXAPE_SDK=${PROJECT_SOURCE_DIR}/sdk" "-DCMAKE_PREFIX_PATH=${CMAKE_PREFIX_PATH}"
                "-DCMAKE_BUILD_TYPE=Release" "-DTUXAPE_DIST_DIR=${CMAKE_BINARY_DIR}/sdk-template/dist"
            --test-command ${CMAKE_CTEST_COMMAND} --output-on-failure)
    set_tests_properties(sdk_template PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;XDG_CONFIG_HOME=${CMAKE_CURRENT_BINARY_DIR}/config/sdk_template"
        LABELS slow TIMEOUT 600)

    # A plugin for gui_plugins to pack into an archive and install. It is
    # built as a plugin is: against the SDK's plugin.h and Qt, nothing else.
    add_library(plugin_sample MODULE plugin_sample.cpp)
    set_target_properties(plugin_sample PROPERTIES AUTOMOC ON)
    target_include_directories(plugin_sample PRIVATE ${PROJECT_SOURCE_DIR}/sdk)
    target_link_libraries(plugin_sample PRIVATE Qt6::Widgets)
    add_dependencies(gui_plugins plugin_sample)
    target_compile_definitions(gui_plugins PRIVATE TUXAPE_TEST_PLUGIN="$<TARGET_FILE:plugin_sample>")

    # The plugins' signatures.
    add_executable(plugin_sign plugin_sign.cpp)
    target_link_libraries(plugin_sign PRIVATE tuxape_sign)
    add_test(NAME plugin_sign COMMAND plugin_sign)

    # The layout of the structures plugins are given, which never changes.
    add_executable(plugin_abi plugin_abi.cpp)
    target_include_directories(plugin_abi PRIVATE ${PROJECT_SOURCE_DIR}/sdk)
    target_link_libraries(plugin_abi PRIVATE Qt6::Gui)
    add_test(NAME plugin_abi COMMAND plugin_abi)
endif()
