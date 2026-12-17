cmake_minimum_required(VERSION 3.13)
project(relight-merge)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_FIND_FRAMEWORK LAST)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

if (APPLE)
	set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum OS X deployment version" FORCE)
	SET(CMAKE_INSTALL_RPATH $ORIGIN/../Frameworks)
	set(CMAKE_INSTALL_RPATH_USE_LINK_PATH TRUE)
endif()

SET(HEADERS
	../src/getopt.h
	../src/rti.h
	../src/jpeg_decoder.h
	../src/image_decoder.h
	../src/tiff_decoder.h
	../src/png_decoder.h
	../src/exr_decoder.h
	../src/miniz.h
	../src/imageset.h
	../src/exif.h
	../src/colorprofile.h
	../src/icc_profiles.h
	../src/lp.h
	../src/jpeg_encoder.h
	../src/lens.h
	../src/dome.h
	../src/sphere.h
	../src/crop.h
	../src/cli/rtibuilder.h
)

SET(SOURCES
	main.cpp
	../src/getopt.cpp
	../src/rti.cpp
	../src/jpeg_decoder.cpp
	../src/image_decoder.cpp
	../src/tiff_decoder.cpp
	../src/png_decoder.cpp
	../src/exr_decoder.cpp
	../src/miniz.c
	../src/imageset.cpp
	../src/exif.cpp
	../src/colorprofile.cpp
	../src/lp.cpp
	../src/jpeg_encoder.cpp
	../src/icc_profiles.cpp
	../src/lens.cpp
	../src/dome.cpp
	../src/sphere.cpp
	../src/crop.cpp
	../src/cli/rtibuilder.cpp
)

set(RESOURCES
	../src/icc_profiles.qrc
)

add_executable(relight-merge ${HEADERS} ${SOURCES} ${RESOURCES})

#conflicting qt versions includes in mac
set_target_properties(Qt6::Core Qt6::Gui Qt6::Concurrent PROPERTIES
    NO_SYSTEM_FROM_IMPORTED ON
)

target_include_directories(
	relight-merge PUBLIC 
		${CMAKE_CURRENT_SOURCE_DIR}
		${JPEG_INCLUDE_DIR}
		../src)

if(Eigen3_FOUND)
	target_link_libraries(relight-merge PUBLIC Eigen3::Eigen)
else()
	target_include_directories(relight-merge PUBLIC ${EIGEN3_INCLUDE_DIR})
endif()		

target_link_libraries(
	relight-merge PUBLIC
		${JPEG_LIBRARIES}
		TIFF::TIFF
		PNG::PNG
		OpenMP::OpenMP_CXX
		${RELIGHT_QT}::Core
		${RELIGHT_QT}::Gui
		${RELIGHT_QT}::Concurrent
		${LCMS2_LIBRARIES})

target_link_libraries(relight-merge PUBLIC project_exiv2)

target_include_directories(relight-merge PRIVATE ${LCMS2_INCLUDE_DIRS})
target_compile_definitions(relight-merge PUBLIC HAVE_LCMS2)

target_compile_definitions(relight-merge PUBLIC _USE_MATH_DEFINES NOMINMAX)

if (INSTALL_TO_UNIX_LAYOUT)
	set(RELIGHT_INSTALL_BIN_DIR ${CMAKE_INSTALL_BINDIR})
else()
	if (APPLE AND MACOSX_MAKE_BUNDLE)
		set(RELIGHT_INSTALL_BIN_DIR ${CMAKE_INSTALL_PREFIX}/relightlab.app/Contents/MacOS/)
	else()
		set(RELIGHT_INSTALL_BIN_DIR ${CMAKE_INSTALL_PREFIX})
	endif()
endif()

install (TARGETS relight-merge 
	DESTINATION ${RELIGHT_INSTALL_BIN_DIR})

