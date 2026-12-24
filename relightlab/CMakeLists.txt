cmake_minimum_required(VERSION 3.12)
project(relightlab)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_FIND_FRAMEWORK LAST)

find_package(
	${RELIGHT_QT}
	COMPONENTS Core Gui Widgets Concurrent Xml Svg
	REQUIRED)
find_package(OpenMP)


set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTORCC ON)


if (APPLE)
	set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum OS X deployment version" FORCE)
	SET(CMAKE_INSTALL_RPATH $ORIGIN/../Frameworks)
	set(CMAKE_INSTALL_RPATH_USE_LINK_PATH TRUE)
else()
	#opencv deply fails on mac, qt is not in the path it seems.	
    #OPENCV not needed for the moment.
	#set(OPENCV_RELIGHT_LIBS opencv_core  opencv_imgcodecs opencv_imgproc opencv_video)
	#add_compile_definitions(WITH_OPENCV)
endif()





set (RELIGHT_HEADERS
    processqueue.h 
    ../src/dome.h 
    ../src/exif.h 
    ../src/image.h 
    ../src/lens.h 
    ../src/lp.h 
    ../src/measure.h 
    ../src/project.h 
    ../src/sphere.h 
    ../src/white.h
    ../src/align/align.h
    ../src/align/autoalign.h
    ../src/align/align_task.h
    ../src/normals/bni_normal_integration.h
    ../src/normals/fft_normal_integration.h
    ../src/normals/fast_gaussian_blur.cpp
    ../src/normals/normalstask.h
    ../src/normals/normalsworker.h
    ../src/normals/normals_parameters.h
    ../src/crop.h
    ../src/rti/rtitask.h
    ../src/rti/rtiparameters.h
    ../src/cli/rtibuilder.h
    ../src/task.h 
    ../src/deepzoom.h
    ../src/rti.h
    ../src/legacy_rti.h
    ../src/imageset.h
    ../src/colorprofile.h
    ../src/jpeg_decoder.h
    ../src/image_decoder.h
    ../src/tiff_decoder.h
    ../src/png_decoder.h
    ../src/exr_decoder.h
    ../src/miniz.h
    ../src/jpeg_encoder.h
    ../src/icc_profiles.h
    ../src/normals/flatnormals.h
    ../src/network/httpserver.h
    ../src/brdf/brdftask.h
    ../src/brdf/brdfparameters.h
    alignrow.h
    alignframe.h
    alignframe.h
    canvas.h 
    lightgeometry.h 
    mainwindow.h 
    mainwindow.h 
    preferences.h 
    recentprojects.h 
    reflectionview.h 
    relightapp.h 
    sphererow.h 
    tabwidget.h 
    imageframe.h 
    imageview.h
    homeframe.h 
    imagelist.h 
    flowlayout.h 
    imagegrid.h 
    lightsframe.h 
    markerdialog.h
    domepanel.h 
    directionsview.h 
    sphereframe.h 
    spherepicking.h 
    verifyview.h 
    verifydialog.h 
    helpbutton.h 
    cropframe.h 
    rtiframe.h
    zoom.h
    queueframe.h
    queueitem.h
    historytask.h
    normalsframe.h
    normalsplan.h
    planrow.h
    planepicking.h
    scaleframe.h
    imagecropper.h
    brdfframe.h

    brdfplan.h
    convertdialog.h
)

set (RELIGHTLAB_SOURCES
	main.cpp 
    zoom.cpp 
    processqueue.cpp 
    ../src/dome.cpp 
    ../src/exif.cpp 
    ../src/image.cpp 
    ../src/lens.cpp 
    ../src/lp.cpp 
    ../src/measure.cpp 
    ../src/project.cpp 
    ../src/sphere.cpp 
    ../src/white.cpp 
    ../src/align/align.cpp 
    ../src/align/align_task.cpp
    ../src/align/autoalign.cpp
    ../src/normals/flatnormals.cpp
    ../src/normals/bni_normal_integration.cpp
    ../src/normals/fft_normal_integration.cpp
    ../src/normals/fast_gaussian_blur.cpp
    ../src/normals/normals_parameters.cpp
    ../src/normals/normalstask.cpp
    ../src/normals/normalsworker.cpp
    ../src/task.cpp 
    ../src/crop.cpp
    ../src/rti/rtitask.cpp
    ../src/rti/rtiparameters.cpp
    ../src/cli/rtibuilder.cpp
    ../src/cli/convert_rti.cpp
    ../src/deepzoom.cpp
    ../src/rti.cpp
    ../src/legacy_rti.cpp
    ../src/imageset.cpp
    ../src/colorprofile.cpp
    ../src/jpeg_decoder.cpp
    ../src/image_decoder.cpp
    ../src/tiff_decoder.cpp
    ../src/png_decoder.cpp
    ../src/exr_decoder.cpp
    ../src/miniz.c
    ../src/jpeg_encoder.cpp
    ../src/icc_profiles.cpp
    ../src/network/httpserver.cpp
    ../src/brdf/brdftask.cpp
    ../src/brdf/brdfparameters.cpp
    alignframe.cpp
    alignpicking.cpp
    alignrow.cpp
    canvas.cpp 
    domepanel.cpp 
    lightgeometry.cpp 
    mainwindow.cpp 
    preferences.cpp 
    recentprojects.cpp 
    reflectionview.cpp 
    relightapp.cpp 
    sphererow.cpp 
    tabwidget.cpp 
    imageframe.cpp
    imageview.cpp 
    homeframe.cpp 
    imagelist.cpp 
    flowlayout.cpp 
    imagegrid.cpp 
    lightsframe.cpp 
    markerdialog.cpp
    directionsview.cpp 
    sphereframe.cpp 
    spherepicking.cpp 
    verifyview.cpp 
    verifydialog.cpp 
    helpbutton.cpp 
    cropframe.cpp
    rtiframe.cpp
    rtirecents.cpp
    rtiplan.cpp
    queueframe.cpp
    queueitem.cpp
    historytask.cpp
    normalsframe.cpp
    normalsplan.cpp
    planrow.cpp
    planepicking.cpp
    scaleframe.cpp
    imagecropper.cpp
    brdfframe.cpp
    brdfplan.cpp
    convertdialog.cpp
)


set (RELIGHTLAB_RESOURCES
    res.qrc
    ../src/icc_profiles.qrc
)

if (WIN32)
    list(APPEND RELIGHTLAB_RESOURCES ${CMAKE_CURRENT_SOURCE_DIR}/../deploy/Windows/relightlab.rc)
endif()

file(GLOB ASSM_SOURCES ../external/assm/SurfaceMesh.cpp ../external/assm/algorithms/*.cpp)
file(GLOB ASSM_HEADERS ../external/assm/*.h ../external/assm/algorithms/*.h)


add_executable(relightlab WIN32 ${MACOSX_EXE_TARGET_OPTION} ${RELIGHTLAB_HEADERS} ${RELIGHTLAB_SOURCES} ${ASSM_SOURCES} ${ASSM_HEADERS} ${RELIGHTLAB_RESOURCES})

set_target_properties(Qt6::Core Qt6::Gui Qt6::Concurrent PROPERTIES
    NO_SYSTEM_FROM_IMPORTED ON
)
#conflicting qt versions includes in mac
set_target_properties(Qt6::Core Qt6::Gui Qt6::Concurrent Qt6::Widgets Qt6::Xml Qt6::Svg PROPERTIES
    NO_SYSTEM_FROM_IMPORTED ON
)

target_include_directories(
	relightlab PUBLIC 
		${CMAKE_CURRENT_SOURCE_DIR}
		${JPEG_INCLUDE_DIR}
#		${OpenCV_INCLUDE_DIRS}
		../external
		../src
	)
	
if(Eigen3_FOUND)
	target_link_libraries(relightlab PUBLIC Eigen3::Eigen)
else()
	target_include_directories(relightlab PUBLIC ${EIGEN3_INCLUDE_DIR})
endif()

target_link_libraries(
	relightlab PUBLIC
		${JPEG_LIBRARIES}
		TIFF::TIFF
		PNG::PNG
		OpenMP::OpenMP_CXX
#		${OPENCV_RELIGHT_LIBS}
		${RELIGHT_QT}::Core
		${RELIGHT_QT}::Gui
		${RELIGHT_QT}::Widgets
		${RELIGHT_QT}::Concurrent
        ${RELIGHT_QT}::Xml
        ${RELIGHT_QT}::Svg
        ${LCMS2_LIBRARIES}
        project_exiv2
)

target_include_directories(relightlab PRIVATE ${LCMS2_INCLUDE_DIRS})
target_compile_definitions(relightlab PUBLIC HAVE_LCMS2)

target_compile_definitions(relightlab PUBLIC _USE_MATH_DEFINES NOMINMAX)

target_compile_definitions(relightlab
	PUBLIC
		RELIGHT_VERSION=${RELIGHT_VERSION})

if (APPLE)

	set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/../deploy/relightlab.icns PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")
	file(COPY ${CMAKE_CURRENT_SOURCE_DIR}/../deploy/relightlab.icns DESTINATION "${CMAKE_CURRENT_BINARY_DIR}/relightlab.app/Contents/Resources/")
	set_target_properties(relightlab PROPERTIES 
		MACOSX_BUNDLE_ICON_FILE relightlab.icns
		MACOSX_BUNDLE_BUNDLE_VERSION "${RELIGHT_VERSION}"
		MACOSX_BUNDLE_SHORT_VERSION_STRING "${RELIGHT_VERSION}"
		MACOSX_BUNDLE_INFO_STRING "Relight ${RELIGHT_VERSION}"
		MACOSX_BUNDLE_COPYRIGHT "Copyright VCG-ISTI-CNR © 2005-2023. All rights reserved."
		)
	
	set_additional_settings_info_plist(
		TARGET relightlab
		FILE ${CMAKE_CURRENT_BINARY_DIR}/relightlab.app/Contents/Info.plist)
endif()

if (INSTALL_TO_UNIX_LAYOUT)
	set(RELIGHT_INSTALL_BIN_DIR ${CMAKE_INSTALL_BINDIR})
else()
	set(RELIGHT_INSTALL_BIN_DIR .)
endif()

install (TARGETS relightlab DESTINATION ${RELIGHT_INSTALL_BIN_DIR})

