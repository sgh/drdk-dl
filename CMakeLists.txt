cmake_minimum_required(VERSION 3.20)
project( drdk-dl )

set(CMAKE_CXX_STANDARD 23)

if(CMAKE_COMPILER_IS_GNUCXX)
	set(CMAKE_CXX_FLAGS "-Wall -Wextra")
	set(CMAKE_CXX_FLAGS_DEBUG "-fsanitize=address")
endif()

if (NOT CMAKE_BUILD_TYPE)
	set(CMAKE_BUILD_TYPE "Release")
endif()

set(SOURCES main.cpp)

set(USE_QT FALSE)
if (WIN32)
	set(USE_QT TRUE)
endif()

if (NOT USE_QT)
	find_package( PkgConfig )
	pkg_check_modules(PC_LIBJSONC REQUIRED json-c)
	pkg_check_modules(PC_LIBCURL REQUIRED libcurl)
	list(APPEND SOURCES curl.cpp json-c.cpp)
else()
	list(APPEND SOURCES qt.cpp)
endif()


# I assume that libraries are in standard locations. This is just to make sure
# the build bails out if the libraries are not found.

add_executable( drdk-dl ${SOURCES} )

if (NOT WIN32)
	target_link_libraries(drdk-dl curl json-c crypto)
endif()

if (USE_QT)
	find_package(Qt5Core REQUIRED)
	find_package(Qt5Network REQUIRED)
	target_link_libraries(drdk-dl Qt5::Core Qt5::Network)
endif()
