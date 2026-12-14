include(FetchContent)
set(archive "${PROJECT_SOURCE_DIR}/out/deps/pm.zip")
if(NOT EXISTS "${archive}")
  set(archive "https://codeload.github.com/GameTechDev/PresentMon/zip/95d0312ab564d89f4b98278a3501ba347259f6cb")
endif()
FetchContent_Declare(presentmon URL "${archive}"
  URL_HASH SHA256=2c84ff32cb52142c2ae3dc398f3afd1d37a602b63eb8c8ea4f3b9707bea49cdb
  SOURCE_SUBDIR PresentData)
FetchContent_MakeAvailable(presentmon)
set(pd "${presentmon_SOURCE_DIR}/PresentData")
set(util "${presentmon_SOURCE_DIR}/IntelPresentMon/CommonUtilities")
add_library(presentdata STATIC src/frames.cpp
  src/pm_log.cpp ${util}/Memory.cpp
  ${pd}/Debug.cpp ${pd}/GpuTrace.cpp ${pd}/InterPresentActivity.cpp
  ${pd}/NvidiaTraceConsumer.cpp ${pd}/PresentMonTraceConsumer.cpp
  ${pd}/PresentMonTraceSession.cpp ${pd}/TraceConsumer.cpp ${pd}/TraceLogging.cpp
  ${util}/Hash.cpp ${util}/Exception.cpp ${util}/PrecisionWaiter.cpp ${util}/Qpc.cpp
  ${util}/win/Utilities.cpp ${util}/log/ErrorCode.cpp
  ${util}/win/Handle.cpp ${util}/win/HrError.cpp ${util}/str/String.cpp
  ${util}/log/GlobalPolicy.cpp ${util}/log/StackTrace.cpp ${util}/log/PanicLogger.cpp)
target_compile_options(presentdata PRIVATE /std:c++latest /Zc:inline /W1)
target_compile_definitions(presentdata PUBLIC PMLOG_BUILD_LEVEL=None PRESENTMON_ENABLE_DEBUG_TRACE=0)
target_include_directories(presentdata SYSTEM PUBLIC "${presentmon_SOURCE_DIR}")
target_link_libraries(presentdata PUBLIC advapi32 tdh dbghelp)
