# The shared core for Kotlin. Also built on the PC, for the tests in app/src/test.
if(NOT ANDROID)
  find_package(JNI REQUIRED)
  include_directories(${JNI_INCLUDE_DIRS})
endif()
add_library(imadoko SHARED imadoko_jni.cpp)
target_compile_definitions(imadoko PRIVATE APP_VERSION="${PROJECT_VERSION}")
target_link_libraries(imadoko PRIVATE imdk)
