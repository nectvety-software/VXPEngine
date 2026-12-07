set(TARGET_NAME "main")
set(SOURCES
  "${CMAKE_SOURCE_DIR}/src/main.cpp"
  "${CMAKE_SOURCE_DIR}/src/showcase.cpp"
  "${CMAKE_SOURCE_DIR}/src/mesh.cpp")
add_exec_vxp(${TARGET_NAME} SRCS ${SOURCES} RESOURCES resources APP_NAME "${APP_NAME}" APPID "${APPID}" CERT "${CERT}" CERTID "${CERTID}" IMSI "${IMSI}" BACKGROUND ${BACKGROUND} API "${API}" RAM "${RAM}")
target_include_directories(${TARGET_NAME} PRIVATE
  "${CMAKE_SOURCE_DIR}/src"
  "${CMAKE_SOURCE_DIR}/../../engine/coremre/include")
target_link_libraries(${TARGET_NAME} mreapi coremre)
target_compile_definitions(${TARGET_NAME} PRIVATE VXPE_APP_ID=${APPID})
if(${CMAKE_SYSTEM_NAME} STREQUAL "Generic")
  target_link_libraries(${TARGET_NAME} -lm)
endif()
