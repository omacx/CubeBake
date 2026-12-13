# Some 26.05 SDK installations ship Color.h declarations missing the <T>
# present in Color.inl. Repair only this exact defect in a build-local overlay;
# never modify the installed engine. Correct SDKs do not use the overlay.
set(impostor_color_header "${LY_ROOT_FOLDER}/Code/Framework/AzCore/AzCore/Math/Color.h")
if(EXISTS "${impostor_color_header}")
    file(READ "${impostor_color_header}" impostor_color_text)
    if(impostor_color_text MATCHES "requires AZStd::is_integral_v[\r\n]")
        message(WARNING "BoxImpostor: applying build-local repair for malformed SDK Color.h constraints")
        string(REPLACE "requires AZStd::is_integral_v\n" "requires AZStd::is_integral_v<T>\n" impostor_color_text "${impostor_color_text}")
        string(REPLACE "requires AZStd::is_floating_point_v\n" "requires AZStd::is_floating_point_v<T>\n" impostor_color_text "${impostor_color_text}")
        set(impostor_overlay "${CMAKE_CURRENT_BINARY_DIR}/sdk-compat")
        file(MAKE_DIRECTORY "${impostor_overlay}/AzCore/Math")
        file(WRITE "${impostor_overlay}/AzCore/Math/Color.h" "${impostor_color_text}")
        target_include_directories(${gem_name}.API BEFORE INTERFACE "${impostor_overlay}")
        foreach(impostor_target ${gem_name}.Private.Object ${gem_name} ${gem_name}.Editor.Private.Object ${gem_name}.Editor)
            if(TARGET ${impostor_target})
                target_include_directories(${impostor_target} BEFORE PRIVATE "${impostor_overlay}")
            endif()
        endforeach()
    endif()
endif()


