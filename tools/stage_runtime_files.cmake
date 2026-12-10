if(NOT DEFINED DEST OR NOT DEFINED TEMPLATE)
  message(FATAL_ERROR "DEST and TEMPLATE are required")
endif()
file(MAKE_DIRECTORY "${DEST}/垃圾软件/Logs" "${DEST}/垃圾软件/Resources")
# 用户配置仅首次部署时提供，后续构建不覆盖。
if(NOT EXISTS "${DEST}/垃圾软件/垃圾文件.ini")
  configure_file("${TEMPLATE}" "${DEST}/垃圾软件/垃圾文件.ini" COPYONLY)
endif()

configure_file("${CMAKE_CURRENT_LIST_DIR}/../THIRD_PARTY_NOTICES.md" "${DEST}/THIRD_PARTY_NOTICES.md" COPYONLY)
