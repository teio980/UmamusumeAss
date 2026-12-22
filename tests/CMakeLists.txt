add_subdirectory(Connection)
add_subdirectory(Vision)
add_subdirectory(Recognition)
add_subdirectory(Resources)
add_subdirectory(TaskEngine)
add_subdirectory(GameTasks)
add_subdirectory(Career)
add_subdirectory(Runtime)
add_subdirectory(GameData)

find_program(DOTNET_EXECUTABLE dotnet REQUIRED)
add_test(
  NAME ManagedBridgeTests
  COMMAND "${CMAKE_COMMAND}" -E env
    "UMA_NATIVE_INTEGRATION=1"
    "UMA_INTEGRATION_HOST_PATH=${CMAKE_SOURCE_DIR}/tools/Umamusume.CoreBridge.IntegrationHost/bin/Release/net10.0/Umamusume.CoreBridge.IntegrationHost.dll"
    "UMA_FAKE_ADB_PATH=$<TARGET_FILE:UmaFakeAdb>"
    "UMA_NUMERIC_OCR_WORKER_PATH=$<TARGET_FILE:UmaNumericOcrWorker>"
    "TESSDATA_PREFIX=${CMAKE_SOURCE_DIR}/resource/tessdata"
    "${DOTNET_EXECUTABLE}" test
    "${CMAKE_SOURCE_DIR}/tests/Umamusume.CoreBridge.Tests/Umamusume.CoreBridge.Tests.csproj"
    -c Release
    "--property:NativeDllPath=$<TARGET_FILE:UmaAssistantCore>"
    "--property:FakeAdbPath=$<TARGET_FILE:UmaFakeAdb>"
  WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)

add_test(
  NAME AppCoreTests
  COMMAND "${CMAKE_COMMAND}" -E env
    "UMA_NUMERIC_OCR_WORKER_PATH=$<TARGET_FILE:UmaNumericOcrWorker>"
    "TESSDATA_PREFIX=${CMAKE_SOURCE_DIR}/resource/tessdata"
    "${DOTNET_EXECUTABLE}" test
    "${CMAKE_SOURCE_DIR}/tests/Umamusume.AppCore.Tests/Umamusume.AppCore.Tests.csproj"
    -c Release
    "--filter"
    "FullyQualifiedName!~LiveDeviceVerificationTests"
    "--property:NativeDllPath=$<TARGET_FILE:UmaAssistantCore>"
  WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)

if(WIN32)
  add_test(
    NAME WpfGuiTests
    COMMAND "${CMAKE_COMMAND}" -E env
      "DOTNET_CLI_TELEMETRY_OPTOUT=1"
      "UMA_NUMERIC_OCR_WORKER_PATH=$<TARGET_FILE:UmaNumericOcrWorker>"
      "TESSDATA_PREFIX=${CMAKE_SOURCE_DIR}/resource/tessdata"
      "${DOTNET_EXECUTABLE}" test
      "${CMAKE_SOURCE_DIR}/tests/UmamusumeWpfGui.Tests/UmamusumeWpfGui.Tests.csproj"
      -c Release
      "-p:SkipNativeRuntimeBuild=true"
      "--filter"
      "FullyQualifiedName~PackageLayoutTests"
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
  )
endif()

# These build shared projects into the same bin/obj folders, so they must not
# overlap when ctest runs with -j.
set(uma_dotnet_tests ManagedBridgeTests AppCoreTests)
if(WIN32)
  list(APPEND uma_dotnet_tests WpfGuiTests)
endif()
set_tests_properties(${uma_dotnet_tests} PROPERTIES RESOURCE_LOCK dotnet-build)
