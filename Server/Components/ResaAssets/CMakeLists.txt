get_filename_component(ProjectId ${CMAKE_CURRENT_SOURCE_DIR} NAME)
add_server_component(${ProjectId})

target_include_directories(${ProjectId} PRIVATE
	${CMAKE_SOURCE_DIR}/lib/cpp-httplib
	${CMAKE_SOURCE_DIR}/lib/tomlplusplus
)

target_link_libraries(${ProjectId} PRIVATE
	CONAN_PKG::ghc-filesystem
	CONAN_PKG::openssl
	CONAN_PKG::nlohmann_json
	CONAN_PKG::zstd
	CONAN_PKG::lz4
	CONAN_PKG::zlib
)
