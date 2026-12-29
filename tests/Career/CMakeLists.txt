include(Catch)

set(CareerTests_SOURCES
  CareerTests.cpp
  CareerDomainParityTests.cpp
  CareerTransitionPolicyTests.cpp
  CareerBehaviorRegressionTests.cpp
  CareerObservationValueTests.cpp
  CareerRuntimeReplayTests.cpp
  CareerTurnConfirmationSpeedTests.cpp
  CareerActionResourceTests.cpp
  CareerRaceIntentReplayTests.cpp
  CareerClawMachineFlowTests.cpp
  CareerPackageInspectionTests.cpp
  UraTrainingScannerTests.cpp
  UraTrainingVisualReplayTests.cpp
  ScenarioPatchTests.cpp
  GrandConcertLessonTests.cpp
  ClimaxScenarioTests.cpp
  AoharuScenarioTests.cpp
  GrandMastersScenarioTests.cpp
)

function(uma_add_career_tests TARGET)
  add_executable(${TARGET} ${CareerTests_SOURCES} ${ARGN})
  target_include_directories(${TARGET} PRIVATE ${CMAKE_SOURCE_DIR})
  target_compile_definitions(${TARGET} PRIVATE
    CMAKE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
    UMA_NUMERIC_OCR_WORKER_PATH="$<TARGET_FILE:UmaNumericOcrWorker>"
  )
  target_link_libraries(${TARGET} PRIVATE
    Catch2::Catch2WithMain
    UmaAssistantCareerRuntime
    UmaAssistantUraScenario
    UmaAssistantUraCareer
    UmaAssistantGrandConcertScenario
    UmaAssistantClimaxScenario
    UmaAssistantAoharuScenario
    UmaAssistantGrandMastersScenario
    UmaAssistantBuiltinScenarios
  )
  add_dependencies(${TARGET} UmaNumericOcrWorker)
  uma_add_strict_warnings(${TARGET})
endfunction()

uma_add_career_tests(CareerTests)
catch_discover_tests(CareerTests DISCOVERY_MODE PRE_TEST)

# macOS reads text with Apple Vision and other platforms with Tesseract, so a
# screen can read fine on a Mac and fail on Windows. This target repeats the
# Career tests on a Mac with the Tesseract recognizer. The two sources below
# replace the same objects in UmaAssistantOcr and UmaAssistantCareerRuntime:
# the linker never pulls an archive member whose symbols are already defined.
# Run only these: ctest --preset osx-arm64 -R "^Tesseract: " -j 8
if(APPLE)
  uma_add_career_tests(CareerTestsTesseract
    ${CMAKE_SOURCE_DIR}/src/UmaAssistantCore/Recognition/WindowsOcrRecognizer.cpp
    ${CMAKE_SOURCE_DIR}/src/UmaAssistantCore/Career/CareerObservationReader.cpp
  )
  target_compile_definitions(CareerTestsTesseract PRIVATE UMA_TEXT_OCR_TESSERACT=1)
  catch_discover_tests(CareerTestsTesseract
    DISCOVERY_MODE PRE_TEST
    TEST_PREFIX "Tesseract: "
    PROPERTIES ENVIRONMENT "TESSDATA_PREFIX=${CMAKE_SOURCE_DIR}/resource/tessdata"
  )
endif()
