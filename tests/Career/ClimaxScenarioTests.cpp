#include <catch2/catch_test_macros.hpp>

#include "UmaAssistantCore/Career/CareerTrainingFlowRegistry.hpp"
#include "UmaAssistantCore/Career/Scenarios/BuiltinScenarios.hpp"
#include "UmaAssistantCore/CareerDomain/Scenarios/Climax/ClimaxPolicy.hpp"
#include "UmaAssistantCore/CareerDomain/Scenarios/Climax/ClimaxScenarioModule.hpp"

#include <optional>
#include <string>

using namespace UmaAssistant::CareerDomain;
using namespace UmaAssistant::CareerDomain::Climax;

namespace
{

CareerObservation MainObservation(
    int turnIndex,
    const std::string& turnPosition,
    const std::string& goalText,
    std::optional<int> turnsToGoal,
    int energy = 80,
    const std::string& mood = "Great")
{
    CareerObservation obs;
    obs.screenId = "career_main";
    obs.screenKind = CareerScreenKind::MainTurn;
    obs.score = 0.95;
    obs.turnPositionText = turnPosition;
    obs.turnIndexEvidence = ObservedValue<int>::Make(turnIndex, 0.95, ObservationSource::Ocr);
    obs.goalText = goalText;
    obs.goalTextEvidence = ObservedValue<std::string>::Make(goalText, 0.95, ObservationSource::Ocr);
    if (turnsToGoal)
    {
        obs.turnsToGoal = *turnsToGoal;
        obs.turnsToGoalEvidence = ObservedValue<int>::Make(*turnsToGoal, 0.95, ObservationSource::Ocr);
    }
    obs.energyPercent = ObservedValue<int>::Make(energy, 0.95, ObservationSource::ColorProbe);
    obs.moodText = mood;
    obs.moodEvidence = ObservedValue<std::string>::Make(mood, 0.95, ObservationSource::Ocr);
    return obs;
}

ScenarioInitialization ClimaxInit()
{
    ScenarioInitialization init;
    init.finalSeriesStages = {"climax_race_1", "climax_race_2", "climax_race_3"};
    init.scenarioObjectives = {
        {"debut_race", 0, "race_result", "junior_debut", {}, "climax_junior_grade_points", std::nullopt, 1, std::nullopt, std::nullopt, std::nullopt},
        {"climax_junior_grade_points", 1, "grade_points", std::nullopt, {}, "climax_classic_grade_points", std::nullopt, std::nullopt, 60, std::nullopt, std::nullopt},
        {"climax_classic_grade_points", 2, "grade_points", std::nullopt, {}, "climax_senior_grade_points", std::nullopt, std::nullopt, 300, std::nullopt, std::nullopt},
        {"climax_senior_grade_points", 3, "grade_points", std::nullopt, {}, "career_goals_complete", std::nullopt, std::nullopt, 300, std::nullopt, std::nullopt},
        {"career_goals_complete", 4, "chain_complete", std::nullopt, {}, "climax_race_1", std::nullopt, std::nullopt, std::nullopt, std::nullopt, std::nullopt},
        {"climax_race_1", 5, "climax_race", "climax_race_1", {}, "climax_race_2", std::nullopt, std::nullopt, std::nullopt, std::nullopt, std::nullopt},
        {"climax_race_2", 6, "climax_race", "climax_race_2", {}, "climax_race_3", std::nullopt, std::nullopt, std::nullopt, std::nullopt, std::nullopt},
        {"climax_race_3", 7, "climax_race", "climax_race_3", {}, "scenario_complete", std::nullopt, std::nullopt, std::nullopt, std::nullopt, std::nullopt},
        {"scenario_complete", 8, "scenario_complete", std::nullopt, {}, std::nullopt, std::nullopt, std::nullopt, std::nullopt, std::nullopt, std::nullopt},
    };
    init.scenarioRaces = {
        {"junior_debut", "DEBUT", "medium", 1800, 3000, "career.runtime_frame:race_result_title_debut", 1, 0.95, false, 0},
        {"climax_race_1", "EX", "mile", 1600, std::nullopt, "", std::nullopt, 0.95, false, 0},
        {"climax_race_2", "EX", "mile", 1600, std::nullopt, "", std::nullopt, 0.95, false, 0},
        {"climax_race_3", "EX", "mile", 1600, std::nullopt, "", std::nullopt, 0.95, false, 0},
    };
    return init;
}

} // namespace

TEST_CASE("Twinkle Star Climax Victory Points follow the placement table", "[Climax]")
{
    CHECK(VictoryPointsForPlacement(1) == 10);
    CHECK(VictoryPointsForPlacement(2) == 8);
    CHECK(VictoryPointsForPlacement(3) == 6);
    CHECK(VictoryPointsForPlacement(4) == 4);
    CHECK(VictoryPointsForPlacement(5) == 3);
    CHECK(VictoryPointsForPlacement(6) == 3);
    CHECK(VictoryPointsForPlacement(7) == 2);
    CHECK(VictoryPointsForPlacement(9) == 2);
    CHECK(VictoryPointsForPlacement(10) == 1);
    CHECK(VictoryPointsForPlacement(13) == 1);
    CHECK(VictoryPointsForPlacement(14) == 0);
    CHECK(VictoryPointsForPlacement(0) == 0);
}

TEST_CASE("Trackblazer parses Grade Points progress from goal text", "[Climax]")
{
    const auto ratio = ParseGradePointsProgress("Grade Points 120/300");
    REQUIRE(ratio.has_value());
    CHECK(ratio->current == 120);
    CHECK(ratio->target == 300);
    CHECK(ratio->RemainingPoints() == 180);

    const auto met = ParseGradePointsProgress("Score 340 / 300");
    REQUIRE(met.has_value());
    CHECK(met->RemainingPoints() == 0);

    const auto remaining = ParseGradePointsProgress("Earn 60 Grade Points");
    REQUIRE(remaining.has_value());
    CHECK(remaining->RemainingPoints() == 60);

    CHECK_FALSE(ParseGradePointsProgress("Place 1st in Arima Kinen").has_value());
    CHECK_FALSE(ParseGradePointsProgress("3,000 fans to go").has_value());
}

TEST_CASE("Trackblazer race pacing balances Grade Point quotas, fatigue, and Summer Camp", "[Climax]")
{
    RacePacingContext context;
    context.turnIndex = 20;
    context.turnsToDeadline = 10;
    context.gradePointsRemaining = 60;
    context.energy = 75;
    CHECK(DecideRacePacing(context).kind == RacePacingKind::ProactiveRace);

    // Two consecutive races with comfortable margin: defer optional racing.
    context.consecutiveRaceTurns = 2;
    context.wouldBeThirdRace = true;
    CHECK(DecideRacePacing(context).kind == RacePacingKind::None);

    // Urgent deadline forces a race even on a third consecutive turn.
    context.turnsToDeadline = 2;
    context.gradePointsRemaining = 80;
    CHECK(DecideRacePacing(context).kind == RacePacingKind::MandatoryRace);

    // Summer Camp protects training when the deadline is not urgent.
    context.turnsToDeadline = 10;
    context.consecutiveRaceTurns = 0;
    context.wouldBeThirdRace = false;
    context.isSummerCamp = true;
    CHECK(DecideRacePacing(context).kind == RacePacingKind::None);

    // Low energy lets rest/recovery happen before optional racing.
    context.isSummerCamp = false;
    context.energy = 30;
    context.restThreshold = 50;
    CHECK(DecideRacePacing(context).kind == RacePacingKind::None);
}

TEST_CASE("Trackblazer Special Shop policy classifies items and respects coins and caps", "[Climax][Shop]")
{
    CHECK(ClassifyShopItem("Boot Camp Megaphone", "Training effectiveness +60%") == ShopItemCategory::TrainingMegaphone);
    CHECK(ClassifyShopItem("Master Cleat Hammer", "Race Bonus +35%") == ShopItemCategory::RaceHammer);
    CHECK(ClassifyShopItem("Royal Bitter Juice", "Energy +100, Mood -1") == ShopItemCategory::EnergyRecovery);
    CHECK(ClassifyShopItem("Plain Cupcake", "Mood +1") == ShopItemCategory::MoodRecovery);
    CHECK(ClassifyShopItem("Speed Scroll", "Speed +15") == ShopItemCategory::StatScroll);
    CHECK(ClassifyShopItem("Good-Luck Charm", "Training failure rate 0%") == ShopItemCategory::GoodLuckCharm);

    SpecialShopView shop;
    shop.coins = 80;
    shop.items = {
        ShopItem{1, "Speed Scroll", "Speed +15", 30, kMaxCopiesPerItem, false, std::nullopt, false},
        ShopItem{2, "Empowering Megaphone", "Training stat gain +60% for 2 turns", 70, 1, true, std::nullopt, false},
        ShopItem{3, "Scholar's Hat", "Gain Fast Learner", 280, 0, false, std::nullopt, false},
    };
    ShopContext context;
    context.approachingSummerCamp = true;

    // Slot 1 is at the 5-copy cap, slot 3 is unaffordable -> buy slot 2.
    const auto decision = DecideShopPurchase(shop, context);
    CHECK(decision.slot == std::optional<int>{2});

    // Blocking slot 2 leaves nothing worth buying.
    context.blockedTitles.push_back("Empowering Megaphone");
    CHECK_FALSE(DecideShopPurchase(shop, context).slot.has_value());
}

TEST_CASE("Trackblazer item usage prioritizes cures, Climax hammers, and recovery", "[Climax][Items]")
{
    ItemBagView bag;
    bag.items = {
        HeldItem{1, "Speed Scroll", "Speed +15", 1},
        HeldItem{2, "Health Remedy", "Cure bad condition", 1},
        HeldItem{3, "Master Cleat Hammer", "Race Bonus +35%", 1},
    };

    ItemUseContext context;
    context.hasBadCondition = true;
    CHECK(DecideItemUsage(bag, context).slot == std::optional<int>{2});

    context.hasBadCondition = false;
    context.preparingForClimaxRace = true;
    CHECK(DecideItemUsage(bag, context).slot == std::optional<int>{3});

    context.preparingForClimaxRace = false;
    CHECK(DecideItemUsage(bag, context).slot == std::optional<int>{1});
}

TEST_CASE("Trackblazer keeps annual Result Pts separate from fans and previous goals", "[Climax]")
{
    ClimaxScenarioModule module;
    module.Initialize(ClimaxInit());
    CareerState state;
    module.OnRunStart(state);
    CareerObservation list;
    list.screenId = "race_list";
    module.OnObserve(state, list);
    CHECK(state.observedGoalKind == "grade_points");

    auto main = MainObservation(19, "Junior Year Early Oct", "60 Result Pts", 6);
    main.scenarioTexts["grade_points_earned"] = "50 pts";
    state.raceReplayFlowCompleted = true;
    module.ArmGoalCompletionProbe(state);
    module.OnObserve(state, main);
    CHECK_FALSE(module.IsGoalCompletionProbeArmed(state));
    CHECK(module.GradePointsRemaining() == 10);
    main.scenarioTexts["grade_points_earned"] = "70 pts";
    module.OnObserve(state, main);
    CHECK(module.GradePointsRemaining() == 0);
    CHECK_FALSE(module.GetTrainingOverride(state, 50, true).has_value());

    auto next = MainObservation(25, "Classic Year Early Jan", "300 Result Pts", 24);
    module.OnObserve(state, next);
    CHECK_FALSE(module.GradePointsRemaining().has_value());
    CHECK(state.observedGoalKind == "grade_points");

    next = MainObservation(47, "Classic Year Early Dec", "3,000 fans to go", 2);
    next.scenarioTexts["grade_points_left"] = "10 pts";
    module.OnObserve(state, next);
    CHECK(state.observedGoalKind == "grade_points");
    CHECK(module.GradePointsRemaining() == 10);
    auto race = module.GetTrainingOverride(state, 50, true);
    REQUIRE(race);
    CHECK(race->raceTarget == "grade_points");
}

TEST_CASE("ClimaxScenarioModule drives Grade Point pacing and 3-leg Climax finale", "[Climax]")
{
    ClimaxScenarioModule module;
    module.Initialize(ClimaxInit());
    CareerState state;
    module.OnRunStart(state);

    // Career Main with Grade Point goal triggers proactive racing and stays
    // inert on Special Shop / Items until patch flags are declared.
    const auto mainObs = MainObservation(18, "Junior Year Late Sep", "Grade Points 20/60", 6, 80, "Great");
    module.OnObserve(state, mainObs);
    CHECK(module.GradePointsRemaining() == std::optional<int>{40});
    CHECK(state.observedGoalKind == "grade_points");
    CHECK_FALSE(module.GetScreenIntent(state, mainObs).has_value());

    const auto overrideIntent = module.GetTrainingOverride(state, 50, true);
    REQUIRE(overrideIntent.has_value());
    CHECK(overrideIntent->kind == ActionIntentKind::Race);
    CHECK(overrideIntent->raceTarget == "optional_climax");

    // Enter Twinkle Star Climax via goal_complete: training turn before leg 1
    // (turnsToGoal > 0) must not force an immediate race.
    CareerObservation goalComplete;
    goalComplete.screenId = "goal_complete";
    goalComplete.screenKind = CareerScreenKind::GoalUpdate;
    module.OnObserve(state, goalComplete);
    CHECK(state.phaseId == "finale_underway");
    CHECK(state.currentObjectiveId == "climax_race_1");

    const auto prepTurn = MainObservation(73, "Climax", "Twinkle Star Climax", 1, 80, "Great");
    module.OnObserve(state, prepTurn);
    CHECK_FALSE(module.MustRaceNow());
    CHECK_FALSE(module.GetTrainingOverride(state, 50, true).has_value());

    // Placing 2nd in Climax Race 1 awards 8 Victory Points and advances to Race 2
    // instead of failing the run like URA Finale.
    const auto leg1 = module.OnRaceResultConfirmed(state, {"climax_race_1", 2, 0.95});
    CHECK(leg1.applied);
    CHECK_FALSE(leg1.retryPending);
    CHECK(module.ClimaxVictoryPoints() == 8);
    CHECK(state.currentObjectiveId == "climax_race_2");

    const auto leg2 = module.OnRaceResultConfirmed(state, {"climax_race_2", 1, 0.95});
    CHECK(leg2.applied);
    CHECK(module.ClimaxVictoryPoints() == 18);
    CHECK(state.currentObjectiveId == "climax_race_3");

    const auto leg3 = module.OnRaceResultConfirmed(state, {"climax_race_3", 3, 0.95});
    CHECK(leg3.applied);
    CHECK(module.ClimaxVictoryPoints() == 24);
    CHECK(state.phaseId == "finished");
    CHECK(state.currentObjectiveId == "scenario_complete");
}

TEST_CASE("ClimaxScenarioModule registers as a built-in module and training flow", "[Climax]")
{
    UmaAssistant::Career::RegisterBuiltinScenarioModules();
    CHECK(ScenarioRegistry::Instance().HasModule("climax"));
    const auto module = ScenarioRegistry::Instance().CreateModule("climax");
    REQUIRE(module != nullptr);
    CHECK(module->GetScenarioId() == "climax");
    CHECK(module->GetDisplayName() == "Trackblazer");

    UmaAssistant::Career::CareerTrainingFlowRegistry trainingFlows;
    UmaAssistant::Career::RegisterBuiltinTrainingFlows(trainingFlows);
    CHECK(trainingFlows.Create("climax", nullptr) != nullptr);
}

TEST_CASE("Trackblazer item titles tolerate OCR errors but never mix up numbers", "[Climax][Shop]")
{
    REQUIRE(FindItem("Grilled Carrots") != nullptr);
    CHECK(std::string(FindItem("Griiled Carrots")->name) == "Grilled Carrots");
    CHECK(FindItem("Vita 40")->price == 55);
    CHECK(FindItem("Vita 30") == nullptr);
    CHECK(FindItem("Power Manual")->category == ShopItemCategory::StatScroll);
    CHECK(FindItem("Connecting") == nullptr);
}

TEST_CASE("Trackblazer plans purchases within the coins", "[Climax][Shop]")
{
    SpecialShopView shop;
    shop.coins = 100;
    shop.items = {
        ShopItem{1, "Grilled Carrots", "", 40},
        ShopItem{2, "Yummy Cat Food", "", 10},
        ShopItem{3, "Stamina Manual", "", 15},
        ShopItem{4, "Vita 20", "", 35},
        ShopItem{5, "Master Cleat Hammer", "", 40},
        ShopItem{6, "Motivating Megaphone", "", 55},
    };
    ShopContext context;
    context.turnIndex = 13;
    context.energy = 77;
    CHECK(PlanShopPurchases(shop, context) == std::vector<std::string>{"Grilled Carrots", "Motivating Megaphone"});

    // Late in the career friendship is worthless and the finale wants hammers.
    context.turnIndex = 66;
    context.approachingClimax = true;
    CHECK(PlanShopPurchases(shop, context) == std::vector<std::string>{"Master Cleat Hammer", "Motivating Megaphone"});

    // Without a readable balance only one item the game shows as affordable is bought.
    shop.coins.reset();
    CHECK(PlanShopPurchases(shop, context).empty());
    shop.items[2].affordable = true;
    CHECK(PlanShopPurchases(shop, context) == std::vector<std::string>{"Stamina Manual"});
}

TEST_CASE("Trackblazer module shops across a scrolled list and uses permanent items", "[Climax][Shop]")
{
    ClimaxScenarioModule module;
    module.Initialize(ClimaxInit());
    CareerState state;
    module.OnRunStart(state);
    const auto step = [&](const CareerObservation& observation) {
        module.OnObserve(state, observation);
        const auto intent = module.GetScreenIntent(state, observation);
        if (!intent) return std::string{};
        module.OnTurnActionSubmitted(state, *intent, observation);
        return intent->customActionName;
    };
    const auto screen = [](const char* id) {
        CareerObservation observation;
        observation.screenId = id;
        observation.screenKind = CareerScreenKind::ConfirmationDialog;
        return observation;
    };
    struct Row { const char* title; bool checked = false; bool soldOut = false; };
    const auto shopPage = [&](int coins, std::initializer_list<Row> rows) {
        auto observation = screen("climax_special_shop");
        observation.scenarioValues["shop_coins"] = ObservedValue<int>::Make(coins, 0.9, ObservationSource::Ocr);
        int slot = 0;
        for (const auto& row : rows)
        {
            const auto prefix = "shop_item_" + std::to_string(++slot) + "_";
            observation.scenarioTexts[prefix + "title"] = row.title;
            observation.scenarioFlags[prefix + "checked"] = row.checked;
            observation.scenarioFlags[prefix + "affordable"] = true;
            observation.scenarioFlags[prefix + "sold_out"] = row.soldOut;
        }
        return observation;
    };
    const auto itemPage = [&](const char* id, bool carrotsSelected) {
        auto observation = screen(id);
        observation.scenarioTexts["item_bag_1_title"] = "Grilled Carrots";
        observation.scenarioFlags["item_bag_1_selected"] = carrotsSelected;
        observation.scenarioTexts["item_bag_2_title"] = "Motivating Megaphone";
        return observation;
    };

    auto main = MainObservation(13, "Junior Year Early Jul", "60 Result Pts", 12);
    main.scenarioFlags["shop_available"] = true;
    main.scenarioTexts["grade_points_left"] = "50 pts";
    main.scenarioValues["shop_coins"] = ObservedValue<int>::Make(100, 0.9, ObservationSource::Ocr);
    CHECK(step(main) == "action.special_shop");

    CHECK(module.GradePointsRemaining() == std::optional<int>{50});

    // Read down to the end, then select bottom to top.
    CHECK(step(shopPage(100, {{"Grilled Carrots"}, {"Yummy Cat Food"}, {"Stamina Manual"}})) == "shop.scroll_down");
    CHECK(step(shopPage(100, {{"Vita 20"}, {"Master Cleat Hammer"}, {"Motivating Megaphone"}})) == "shop.scroll_down");
    CHECK(step(shopPage(100, {{"Vita 20"}, {"Master Cleat Hammer"}, {"Motivating Megaphone"}})) == "shop.item_3");
    CHECK(step(shopPage(45, {{"Vita 20"}, {"Master Cleat Hammer"}, {"Motivating Megaphone", true}})) == "shop.scroll_up");
    CHECK(step(shopPage(45, {{"Grilled Carrots"}, {"Yummy Cat Food"}, {"Stamina Manual"}})) == "shop.item_1");
    CHECK(step(shopPage(5, {{"Grilled Carrots", true}, {"Yummy Cat Food"}, {"Stamina Manual"}})) == "shop.confirm");

    auto confirmation = screen("climax_shop_confirmation");
    confirmation.scenarioTexts["shop_item_1_title"] = "Grilled Carrots";
    confirmation.scenarioTexts["shop_item_2_title"] = "Motivating Megaphone";
    CHECK(step(confirmation) == "shop.buy");

    // Carrots are used at once; the megaphone waits because this turn races.
    CHECK(step(itemPage("climax_exchange_complete", false)) == "items.slot_1");
    CHECK(step(itemPage("climax_exchange_complete", true)) == "items.confirm_use");
    CHECK(step(screen("climax_item_confirmation")) == "item.use");
    CHECK(step(shopPage(5, {{"Yummy Cat Food"}, {"Stamina Manual"}, {"Vita 20"}})) == "shop.back");

    // Neither the leftover coins nor a second notice reopen the Shop this turn.
    main.scenarioValues["shop_coins"] = ObservedValue<int>::Make(5, 0.9, ObservationSource::Ocr);
    CHECK(step(main).empty());
    CHECK(step(screen("climax_shop_notice")) == "shop_notice.cancel");
}

TEST_CASE("Trackblazer module cancels a purchase it did not plan", "[Climax][Shop]")
{
    ClimaxScenarioModule module;
    module.Initialize(ClimaxInit());
    CareerState state;
    module.OnRunStart(state);
    CareerObservation confirmation;
    confirmation.screenId = "climax_shop_confirmation";
    confirmation.scenarioTexts["shop_item_1_title"] = "Scholar's Hat";
    CHECK(module.GetScreenIntent(state, confirmation)->customActionName == "shop.cancel");
}

TEST_CASE("Trackblazer megaphones wait for training turns and never overlap", "[Climax][Items]")
{
    ItemBagView bag;
    bag.items = {HeldItem{1, "Motivating Megaphone", "", 2}};
    ItemUseContext context;
    CHECK_FALSE(DecideItemUsage(bag, context).slot.has_value());
    context.willTrain = true;
    CHECK(DecideItemUsage(bag, context).slot == std::optional<int>{1});
    context.megaphoneActive = true;
    CHECK_FALSE(DecideItemUsage(bag, context).slot.has_value());
}

TEST_CASE("Trackblazer resumes a committed runner without relaxing the next race guard", "[Climax][ClimaxResume]")
{
    ClimaxScenarioModule module;
    module.Initialize(ClimaxInit());
    CareerState state;
    module.OnRunStart(state, true);
    REQUIRE(module.WouldBeThirdRace());

    CareerObservation runner;
    runner.screenId = "race_runner";
    runner.screenKind = CareerScreenKind::RaceExecution;
    module.OnObserve(state, runner);
    CHECK_FALSE(module.ShouldDeferRace(state));
    CHECK(module.WouldBeThirdRace());

    for (const auto* id : {"race_list", "race_details"})
    {
        CAPTURE(id);
        CareerObservation entry;
        entry.screenId = id;
        entry.screenKind = CareerScreenKind::RaceEntry;
        module.OnObserve(state, entry);
        CHECK(module.ShouldDeferRace(state));
    }
}
