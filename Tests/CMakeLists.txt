cmake_minimum_required(VERSION 3.27.0)

set(CMAKE_CXX_STANDARD 20)
set(PLATFORM_NAME "")
set(LIBS Networks HTTP JSON SocketStreams ssl crypto)
set(BASE_TCP_SERVER_VERSION 1.19.1)
set(GTEST_VERSION 1.18.0)
set(UTILITY_LIBRARY_VERSION 0.13.1)
set(CMAKE_INSTALL_PREFIX ${CMAKE_BINARY_DIR})

project(Tests)

include(FetchContent)

FetchContent_Declare(
    BaseTCPServer
    GIT_REPOSITORY https://github.com/LazyPanda07/BaseTCPServer.git
    GIT_TAG v${BASE_TCP_SERVER_VERSION}
)
FetchContent_Declare(
	UtilityLibrary
	GIT_REPOSITORY https://github.com/LazyPanda07/UtilityLibrary.git
	GIT_TAG v${UTILITY_LIBRARY_VERSION}
)
FetchContent_Declare(
	GTest
	GIT_REPOSITORY https://github.com/google/googletest.git
	GIT_TAG v${GTEST_VERSION}
)

FetchContent_MakeAvailable(BaseTCPServer)
FetchContent_MakeAvailable(UtilityLibrary)
FetchContent_MakeAvailable(GTest)

if (UNIX)
	add_definitions(-D__LINUX__)

	if (${CMAKE_SYSTEM_PROCESSOR} STREQUAL "aarch64")
		set(PLATFORM_NAME LinuxARM)
	else()
		set(PLATFORM_NAME Linux)
	endif()
else ()
	if (${CMAKE_SYSTEM_PROCESSOR} STREQUAL "aarch64")
		set(PLATFORM_NAME WindowsARM)
	else()
		set(PLATFORM_NAME Windows)
	endif()
	
	set(LIBS ${LIBS} crypt32)
endif(UNIX)

add_executable(
	${PROJECT_NAME}
	main.cpp
	server.cpp
)

find_library(OpenSSL PATHS ../Networks/)

target_include_directories(
	${PROJECT_NAME} PUBLIC
	../Networks/include
)

target_link_directories(
	${PROJECT_NAME} PUBLIC
	../Networks/lib
)

target_link_libraries(
	${PROJECT_NAME} PUBLIC
	${LIBS}
	BaseTCPServer
	UtilityLibrary
	GTest::gtest
	GTest::gtest_main
)

install(TARGETS ${PROJECT_NAME} DESTINATION bin)
install(FILES web_socket_server.py DESTINATION bin)
