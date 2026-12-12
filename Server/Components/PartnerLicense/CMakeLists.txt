get_filename_component(ProjectId ${CMAKE_CURRENT_SOURCE_DIR} NAME)
add_server_component(${ProjectId})

target_link_libraries(${ProjectId} PRIVATE
	CONAN_PKG::nlohmann_json
	CONAN_PKG::openssl
)

if(WIN32)
	target_link_libraries(${ProjectId} PRIVATE
		ws2_32
		iphlpapi
	)
endif()
