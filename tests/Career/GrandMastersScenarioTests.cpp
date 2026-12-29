#include <catch2/catch_test_macros.hpp>

#include "UmaAssistantCore/Career/Scenarios/BuiltinScenarios.hpp"
#include "UmaAssistantCore/CareerDomain/Scenarios/GrandMasters/GrandMastersPolicy.hpp"
#include "UmaAssistantCore/CareerDomain/Scenarios/GrandMasters/GrandMastersScenarioModule.hpp"

#include <array>
#include <optional>
#include <string>
#include <vector>

using namespace UmaAssistant::CareerDomain;
using namespace UmaAssistant::CareerDomain::GrandMasters;

namespace
{

constexpr auto R = Goddess::Darley;
constexpr auto B = Goddess::Godolphin;
constexpr auto Y = Goddess::Byerley;

template <typename T>
ObservedValue<T> Read(T value)
{
    return ObservedValue<T>::Make(std::move(value), 0.95, ObservationSource::Ocr);
}

CareerObservation Screen(const std::string& screenId)
{
    CareerObservation obs;
    obs.screenId = screenId;
    obs.score = 0.95;
    return obs;
}

CareerObservation MainObservation(int turnIndex, int energy = 80)
{
    auto obs = Screen("career_main");
    obs.screenKind = CareerScreenKind::MainTurn;
    obs.turnIndexEvidence = Read(turnIndex);
    obs.energyPercent = Read(energy);
    return obs;
}

CareerObservation LearnableTree(Goddess goddess)
{
    auto obs = Screen("grand_masters_insight_tree_learnable");
    for (const auto each : kGoddesses)
        obs.scenarioFlags["wisdom_" + std::string(GoddessName(each))] = each == goddess;
    return obs;
}

void Absorb(GrandMastersScenarioModule& module, CareerState& state, Goddess goddess)
{
    module.OnObserve(state, LearnableTree(goddess));
    module.OnTurnActionSubmitted(state, ActionIntent::MakeAdvance("Absorb."), Screen("grand_masters_absorb_confirmation"));
}

InsightLevels Levels(int darley, int godolphin, int byerley)
{
    InsightLevels levels;
    levels.Set(R, darley);
    levels.Set(B, godolphin);
    levels.Set(Y, byerley);
    return levels;
}

} // namespace

TEST_CASE("Grand Masters year-end races follow each Late December", "[GrandMasters]")
{
    CHECK(NextYearEndRace(1)->raceId == "gm_growth_race");
    CHECK(NextYearEndRace(24)->raceId == "gm_growth_race");
    CHECK(NextYearEndRace(25)->raceId == "gm_wbc");
    CHECK(NextYearEndRace(72)->targetInsightLevel == 3);
    CHECK_FALSE(NextYearEndRace(73).has_value());

    // Captured: "13 turn(s) Until GR" one turn before the debut on turn 12, and
    // "23 turn(s) Until WBC" in Classic Early January.
    CHECK(TurnsUntilYearEndRace(11) == 13);
    CHECK(TurnsUntilYearEndRace(25) == 23);
    CHECK(TurnsUntilYearEndRace(48) == 0);
}

TEST_CASE("Divine Wisdom colour comes from fragments one and five", "[GrandMasters]")
{
    // The captured Insight Tree (insight_tree_learnable_20261213.png).
    CHECK(PredictWisdom({Y, B, B, R, B, B, R, R})->goddess == B);

    CHECK(PredictWisdom({R, B, B, B, R, B, B, B})->goddess == R);
    // The third colour never counts, even with the most fragments.
    CHECK(PredictWisdom({R, Y, Y, Y, B, B, Y, Y})->goddess == B);
    CHECK_FALSE(PredictWisdom({R, Y, Y, Y, B, Y, Y, Y})->goddess.has_value());
    CHECK_FALSE(PredictWisdom({R, B, B}).has_value());
}

TEST_CASE("Only Darley's wisdom waits, and only when the tree can be reopened", "[GrandMasters]")
{
    AbsorbContext context;
    context.goddess = R;
    context.energy = 90;
    context.turnsToYearEndRace = 10;
    CHECK(DecideAbsorb(context).absorb);

    context.canReopenTree = true;
    CHECK_FALSE(DecideAbsorb(context).absorb);
    context.energy = 40;
    CHECK(DecideAbsorb(context).absorb);
    // Close to a year-end race the race bonus is worth the wait, up to the race turn.
    context.turnsToYearEndRace = 2;
    CHECK_FALSE(DecideAbsorb(context).absorb);
    context.energy = 90;
    context.turnsToYearEndRace = 0;
    CHECK(DecideAbsorb(context).absorb);
    // Never longer than two turns.
    context.turnsToYearEndRace = 10;
    context.turnsHeld = 2;
    CHECK(DecideAbsorb(context).absorb);

    context.turnsHeld = 0;
    for (const std::optional<Goddess> goddess : {std::optional{B}, std::optional{Y}, std::optional<Goddess>{}})
    {
        context.goddess = goddess;
        CHECK(DecideAbsorb(context).absorb);
    }
}

TEST_CASE("Goddess choices follow the Insight Levels", "[GrandMasters]")
{
    CHECK(ChooseFinalGoddess(Levels(3, 5, 4)) == B);
    CHECK(ChooseFinalGoddess(Levels(4, 4, 4)) == R);
    CHECK(ChooseFragmentGoddess(Levels(1, 2, 3)) == R);
    CHECK(ChooseFragmentGoddess(Levels(0, 0, 0)) == B);

    InsightLevels partial;
    partial.Set(R, 5);
    CHECK_FALSE(ChooseFinalGoddess(partial).has_value());
    CHECK_FALSE(ChooseFragmentGoddess(partial).has_value());
}

TEST_CASE("Fragment bonus favors goddesses below the next race's target level", "[GrandMasters]")
{
    const auto levels = Levels(0, 1, 5);
    CHECK(FragmentBonus({R, 0}, levels, 20) == 0.0);
    CHECK(FragmentBonus({R, 1}, levels, 20) > FragmentBonus({B, 1}, levels, 20));
    CHECK(FragmentBonus({B, 1}, levels, 20) > FragmentBonus({Y, 1}, levels, 20));
    CHECK(FragmentBonus({B, 2}, levels, 20) > FragmentBonus({B, 1}, levels, 20));
    CHECK(FragmentBonus({std::nullopt, 1}, levels, std::nullopt) > 0.0);
}

TEST_CASE("Grand Masters module registers on the URA base", "[GrandMasters]")
{
    UmaAssistant::Career::RegisterBuiltinScenarioModules();
    auto module = ScenarioRegistry::Instance().CreateModule("grand_masters");
    REQUIRE(module != nullptr);
    CHECK(module->GetScenarioId() == "grand_masters");
    CHECK(module->GetDisplayName() == "Grand Masters");
    CHECK(dynamic_cast<UraScenarioModule*>(module.get()) != nullptr);
}

TEST_CASE("Grand Masters module counts absorbed wisdoms", "[GrandMasters]")
{
    GrandMastersScenarioModule module;
    module.Initialize(ScenarioInitialization{});
    CareerState state;
    module.OnRunStart(state);
    CHECK(module.Levels().Of(B) == 0);

    Absorb(module, state, B);
    CHECK(module.Levels().Of(B) == 1);
    CHECK(module.Levels().Of(R) == 0);
    CHECK_FALSE(module.PendingWisdom().has_value());

    // The absorbed tree confirms the count and does not add to it.
    auto tree = Screen("grand_masters_insight_tree");
    tree.scenarioValues["insight_level_godolphin"] = Read(1);
    tree.scenarioFlags["insight_unobtained_darley"] = true;
    module.OnObserve(state, tree);
    CHECK(module.Levels().Of(B) == 1);

    // A level never jumps or falls; such a reading is a misread.
    tree.scenarioValues["insight_level_godolphin"] = Read(4);
    module.OnObserve(state, tree);
    CHECK(module.Levels().Of(B) == 1);
}

TEST_CASE("Grand Masters module learns the levels of a resumed career from the tree", "[GrandMasters]")
{
    GrandMastersScenarioModule module;
    module.Initialize(ScenarioInitialization{});
    CareerState state;
    module.OnRunStart(state, true);
    CHECK_FALSE(module.Levels().Of(B).has_value());
    CHECK_FALSE(module.RecommendEventOption(state, "Those Who Ran Before").has_value());

    auto tree = LearnableTree(Y);
    tree.scenarioValues["insight_level_darley"] = Read(2);
    tree.scenarioValues["insight_level_godolphin"] = Read(3);
    tree.scenarioValues["insight_level_byerley"] = Read(3);
    module.OnObserve(state, tree);
    CHECK(module.PendingWisdom() == Y);
    module.OnTurnActionSubmitted(state, ActionIntent::MakeAdvance("Absorb."), Screen("grand_masters_absorb_confirmation"));
    CHECK(module.Levels().Of(Y) == 4);

    // Red, blue, yellow.
    CHECK(module.RecommendEventOption(state, "Those Who Ran Before") == 3);
    CHECK(module.RecommendEventOption(state, "A Change of Pace with the Goddesses") == 1);
    CHECK_FALSE(module.RecommendEventOption(state, "Tutorial").has_value());
}

TEST_CASE("Grand Masters module absorbs at once while Career Main cannot reopen the tree", "[GrandMasters]")
{
    GrandMastersScenarioModule module;
    module.Initialize(ScenarioInitialization{});
    CareerState state;
    module.OnRunStart(state);
    module.OnObserve(state, MainObservation(15, 90));

    const auto tree = LearnableTree(R);
    module.OnObserve(state, tree);
    const auto intent = module.GetScreenIntent(state, tree);
    REQUIRE(intent.has_value());
    CHECK(intent->scenarioAction);
    CHECK(intent->customActionName == "tree.absorb");

    // Everything else stays with the shared flow.
    CHECK_FALSE(module.GetScreenIntent(state, MainObservation(15)).has_value());
    CHECK_FALSE(module.GetScreenIntent(state, Screen("grand_masters_wisdom_acquired")).has_value());
    CHECK_FALSE(module.GetScreenIntent(state, Screen("grand_masters_insight_tree")).has_value());
    CHECK_FALSE(module.GetScreenIntent(state, Screen("event_choice")).has_value());
}

TEST_CASE("Grand Masters module keeps Darley's wisdom once Career Main reports it", "[GrandMasters]")
{
    GrandMastersScenarioModule module;
    module.Initialize(ScenarioInitialization{});
    CareerState state;
    module.OnRunStart(state);
    auto main = MainObservation(15, 30);
    main.scenarioFlags["wisdom_ready"] = false;
    module.OnObserve(state, main);
    module.OnTurnActionSubmitted(state, ActionIntent::MakeRest(), Screen("rest_confirmation"));

    // The popup comes before the new turn's Career Main: last turn's Energy decides nothing.
    const auto tree = LearnableTree(R);
    module.OnObserve(state, tree);
    CHECK(module.GetScreenIntent(state, tree)->customActionName == "tree.close");

    main = MainObservation(16, 90);
    main.scenarioFlags["wisdom_ready"] = true;
    module.OnObserve(state, main);
    CHECK_FALSE(module.GetScreenIntent(state, main).has_value());

    // Energy dropped: reopen the tree and absorb.
    main = MainObservation(17, 40);
    main.scenarioFlags["wisdom_ready"] = true;
    module.OnObserve(state, main);
    CHECK(module.GetScreenIntent(state, main)->customActionName == "action.insight_tree");
    module.OnObserve(state, tree);
    CHECK(module.GetScreenIntent(state, tree)->customActionName == "tree.absorb");
}

TEST_CASE("Grand Masters year-end race is mandatory and only recorded", "[GrandMasters]")
{
    GrandMastersScenarioModule module;
    module.Initialize(ScenarioInitialization{});
    CareerState state;
    module.OnRunStart(state, true); // A resumed career assumes two races in a row.
    module.OnObserve(state, MainObservation(24));
    CHECK(module.TurnsToYearEndRace() == 0);

    module.OnObserve(state, Screen("race_runner"));
    CHECK(module.ShouldDeferRace(state));

    module.OnObserve(state, Screen("grand_masters_year_end_race_day"));
    module.OnObserve(state, Screen("grand_masters_year_end_race_details"));
    module.OnObserve(state, Screen("race_runner"));
    CHECK(module.MustRaceNow());
    CHECK_FALSE(module.ShouldDeferRace(state));

    auto result = Screen("grand_masters_year_end_race_result");
    result.scenarioFlags["year_end_race_lost"] = true;
    module.OnObserve(state, result);
    CHECK(module.YearEndResults()[0] == false);
    CHECK_FALSE(module.YearEndResults()[1].has_value());
    CHECK_FALSE(module.MustRaceNow());
    CHECK(state.completedObjectiveIds.empty());

    // The countdown on screen wins over the schedule.
    auto main = MainObservation(25);
    main.scenarioValues["turns_to_year_end_race"] = Read(22);
    module.OnObserve(state, main);
    CHECK(module.TurnsToYearEndRace() == 22);
}

TEST_CASE("Grand Masters trains through GM Underway and races when the countdown ends", "[GrandMasters]")
{
    GrandMastersScenarioModule module;
    module.Initialize(ScenarioInitialization{});
    CareerState state;
    module.OnRunStart(state);
    module.OnObserve(state, Screen("goal_complete"));

    auto main = MainObservation(72);
    main.turnIndexEvidence = ObservedValue<int>::Unknown();
    main.goalTextEvidence = Read<std::string>("Place 1st in Grandmasters");
    main.turnsToGoalEvidence = Read(5);
    main.moodEvidence = Read<std::string>("great");
    module.OnObserve(state, main);
    CHECK_FALSE(module.GetTrainingOverride(state, 50, true).has_value());

    main.turnsToGoalEvidence = Read(0);
    module.OnObserve(state, main);
    const auto race = module.GetTrainingOverride(state, 50, true);
    REQUIRE(race.has_value());
    CHECK(race->kind == ActionIntentKind::Race);
}
