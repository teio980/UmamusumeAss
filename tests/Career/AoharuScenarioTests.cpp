#include <catch2/catch_test_macros.hpp>

#include "UmaAssistantCore/Career/Scenarios/BuiltinScenarios.hpp"
#include "UmaAssistantCore/CareerDomain/Scenarios/Aoharu/AoharuPolicy.hpp"
#include "UmaAssistantCore/CareerDomain/Scenarios/Aoharu/AoharuScenarioModule.hpp"

#include <array>
#include <optional>
#include <string>
#include <vector>

using namespace UmaAssistant::CareerDomain;
using namespace UmaAssistant::CareerDomain::Aoharu;

namespace
{

CareerObservation MainObservation(int turnIndex)
{
    CareerObservation obs;
    obs.screenId = "career_main";
    obs.screenKind = CareerScreenKind::MainTurn;
    obs.score = 0.95;
    obs.turnIndexEvidence = ObservedValue<int>::Make(turnIndex, 0.95, ObservationSource::Ocr);
    return obs;
}

CareerObservation Screen(const std::string& screenId)
{
    CareerObservation obs;
    obs.screenId = screenId;
    obs.score = 0.95;
    return obs;
}

void SetTurn(CareerState& state, int turnIndex)
{
    state.turnIndex = turnIndex;
    state.turnIndexEvidence = ObservedValue<int>::Make(turnIndex, 0.95, ObservationSource::Ocr);
}

} // namespace

TEST_CASE("Unity Cup rounds follow the half-year schedule from Junior Late December", "[Aoharu]")
{
    const auto& schedule = TeamRaceSchedule();
    REQUIRE(schedule.size() == 5);
    CHECK(schedule.front().turnIndex == 24);
    CHECK(schedule.back().turnIndex == 72);
    CHECK(schedule.back().final);
    CHECK(schedule.back().roundId == "unity_cup_finals");

    CHECK(NextTeamRaceRound(1)->round == 1);
    CHECK(NextTeamRaceRound(24)->round == 1);
    CHECK(NextTeamRaceRound(25)->round == 2);
    CHECK(NextTeamRaceRound(61)->round == 5);
    CHECK_FALSE(NextTeamRaceRound(73).has_value());

    CHECK(TurnsUntilTeamRace(20) == 4);
    CHECK(TurnsUntilTeamRace(36) == 0);
    CHECK_FALSE(TurnsUntilTeamRace(75).has_value());
    CHECK(IsTeamRaceTurn(48));
    CHECK_FALSE(IsTeamRaceTurn(47));
}

TEST_CASE("Team Rank text parses and sets the facility level", "[Aoharu]")
{
    CHECK(ParseTeamRank("S+") == TeamRank::SPlus);
    CHECK(ParseTeamRank("S +") == TeamRank::SPlus);
    CHECK(ParseTeamRank("Team Rank: A") == TeamRank::A);
    CHECK(ParseTeamRank(" rank b ") == TeamRank::B);
    CHECK(ParseTeamRank("g") == TeamRank::G);
    CHECK(ParseTeamRank("") == TeamRank::Unknown);
    CHECK(ParseTeamRank("AB") == TeamRank::Unknown);
    CHECK(TeamRankName(TeamRank::SPlus) == "S+");

    CHECK(FacilityLevelForRank(TeamRank::G) == 1);
    CHECK(FacilityLevelForRank(TeamRank::F) == 1);
    CHECK(FacilityLevelForRank(TeamRank::E) == 2);
    CHECK(FacilityLevelForRank(TeamRank::D) == 2);
    CHECK(FacilityLevelForRank(TeamRank::C) == 3);
    CHECK(FacilityLevelForRank(TeamRank::B) == 3);
    CHECK(FacilityLevelForRank(TeamRank::A) == 4);
    CHECK(FacilityLevelForRank(TeamRank::S) == 5);
    CHECK(FacilityLevelForRank(TeamRank::SPlus) == 5);
}

TEST_CASE("Opponent choice takes the strongest team that still looks like a round win", "[Aoharu]")
{
    CHECK(ChooseOpponent({{1, 4}, {2, 5}, {3, 5}}).slot == 1);
    CHECK(ChooseOpponent({{1, 2}, {2, 3}, {3, 5}}).slot == 2);
    // No team reaches three: most favorable, weaker on ties.
    CHECK(ChooseOpponent({{1, 2}, {2, 1}, {3, 2}}).slot == 3);
    // Unread marks never count as wins.
    CHECK(ChooseOpponent({{1, std::nullopt}, {2, 3}, {3, std::nullopt}}).slot == 2);
    CHECK(ChooseOpponent({{1, std::nullopt}, {2, std::nullopt}, {3, std::nullopt}}).slot == 3);
    CHECK_FALSE(ChooseOpponent({}).slot.has_value());
}

TEST_CASE("Unity Training bonus favors bursts and stops after the Unity Cup Finals", "[Aoharu]")
{
    const UnityTrainingSignals none{};
    const UnityTrainingSignals members{2, 0, 0};
    const UnityTrainingSignals burst{1, 1, 0};
    const UnityTrainingSignals extreme{1, 0, 1};
    CHECK(UnityTrainingBonus(none, 30) == 0.0);
    CHECK(UnityTrainingBonus(burst, 30) > UnityTrainingBonus(members, 30));
    CHECK(UnityTrainingBonus(extreme, 30) > UnityTrainingBonus(burst, 30));
    CHECK(UnityTrainingBonus(burst, 30) > UnityTrainingBonus(burst, 60));
    CHECK(UnityTrainingBonus(burst, 73) == 0.0);
    CHECK(UnityTrainingBonus(burst, std::nullopt) > 0.0);
}

TEST_CASE("Unity Cup module registers and runs URA goals", "[Aoharu]")
{
    UmaAssistant::Career::RegisterBuiltinScenarioModules();
    auto module = ScenarioRegistry::Instance().CreateModule("aoharu");
    REQUIRE(module != nullptr);
    CHECK(module->GetScenarioId() == "aoharu");
    CHECK(module->GetDisplayName() == "Unity Cup");
    CHECK(dynamic_cast<UraScenarioModule*>(module.get()) != nullptr);
}

TEST_CASE("Unity Cup module tracks the team race countdown and Team Rank", "[Aoharu]")
{
    AoharuScenarioModule module;
    module.Initialize(ScenarioInitialization{});
    CareerState state;
    module.OnRunStart(state);

    SetTurn(state, 20);
    auto main = MainObservation(20);
    module.OnObserve(state, main);
    CHECK(module.TurnsToTeamRace() == 4);
    CHECK(module.CurrentTeamRank() == TeamRank::Unknown);

    // The countdown on screen wins over the schedule.
    main.scenarioValues["turns_to_team_race"] = ObservedValue<int>::Make(3, 0.95, ObservationSource::Ocr);
    main.scenarioTexts["team_rank"] = "E";
    module.OnObserve(state, main);
    CHECK(module.TurnsToTeamRace() == 3);
    CHECK(module.CurrentTeamRank() == TeamRank::E);

    // An unreadable rank keeps the last one.
    main.scenarioTexts["team_rank"] = "?";
    module.OnObserve(state, main);
    CHECK(module.CurrentTeamRank() == TeamRank::E);
}

TEST_CASE("Unity Cup module counts each round result once", "[Aoharu]")
{
    AoharuScenarioModule module;
    module.Initialize(ScenarioInitialization{});
    CareerState state;
    module.OnRunStart(state);
    const auto finished = [](std::array<bool, 5> wins) {
        auto obs = Screen("aoharu_team_race_finished");
        for (std::size_t i = 0; i < wins.size(); ++i)
            obs.scenarioFlags["race_" + std::to_string(i + 1) + "_won"] = wins[i];
        return obs;
    };

    SetTurn(state, 24);
    module.OnObserve(state, finished({true, true, false, true, true}));
    module.OnObserve(state, finished({true, true, false, true, true}));
    CHECK(module.RoundsWon() == 1);
    CHECK(module.RoundsLost() == 0);

    SetTurn(state, 36);
    module.OnObserve(state, finished({true, false, false, true, false}));
    CHECK(module.RoundsWon() == 1);
    CHECK(module.RoundsLost() == 1);

    // Unread results are not counted.
    SetTurn(state, 48);
    module.OnObserve(state, Screen("aoharu_team_race_finished"));
    CHECK(module.RoundsWon() == 1);
    CHECK(module.RoundsLost() == 1);
}

namespace
{

CareerObservation OpponentSelect(int selected)
{
    auto obs = Screen("aoharu_opponent_select");
    for (int slot = 1; slot <= 3; ++slot)
        obs.scenarioFlags["opponent_" + std::to_string(slot) + "_selected"] = slot == selected;
    return obs;
}

// Marks: 'D' double circle, 'O' circle, 'X' cross.
CareerObservation Confirm(const std::string& marks)
{
    auto obs = Screen("aoharu_team_race_confirm");
    const std::array<std::string, 5> names{"sprint", "mile", "medium", "long", "dirt"};
    for (std::size_t i = 0; i < names.size(); ++i)
    {
        obs.scenarioFlags["mark_" + names[i] + "_ring"] = marks[i] != 'X';
        obs.scenarioFlags["mark_" + names[i] + "_inner"] = marks[i] == 'D';
    }
    return obs;
}

// Plays the opponent pages of one round and returns the actions taken.
std::vector<std::string> PlayOpponents(AoharuScenarioModule& module, const std::array<std::string, 3>& marks)
{
    CareerState state;
    module.OnRunStart(state);
    std::vector<std::string> actions;
    const auto act = [&](const CareerObservation& obs) {
        module.OnObserve(state, obs);
        const auto intent = module.GetScreenIntent(state, obs);
        actions.push_back(intent ? intent->customActionName : "none");
        return actions.back();
    };
    act(Screen("aoharu_team_race_day"));
    int selected = 1;
    bool dialog = false;
    for (int step = 0; step < 40; ++step)
    {
        const auto action = act(dialog ? Confirm(marks[static_cast<std::size_t>(selected - 1)]) : OpponentSelect(selected));
        if (action == "team_race.start" || action == "none") break;
        if (action == "team_race.select") dialog = true;
        else if (action == "team_race.cancel") dialog = false;
        else selected = action.back() - '0';
    }
    return actions;
}

} // namespace

TEST_CASE("Unity Cup module checks opponents from the strongest down", "[Aoharu]")
{
    using Actions = std::vector<std::string>;
    AoharuScenarioModule module;
    module.Initialize(ScenarioInitialization{});

    // The strongest team already looks like a win.
    CHECK(PlayOpponents(module, {"DDDXX", "DDDDD", "DDDDD"})
        == Actions{"team_race.open", "team_race.select", "team_race.start"});
    // The live Preseason Round 1: single circles are not likely wins.
    CHECK(PlayOpponents(module, {"XDXXX", "OODDX", "DDDDD"})
        == Actions{"team_race.open", "team_race.select", "team_race.cancel", "team_race.opponent_2", "team_race.select",
            "team_race.cancel", "team_race.opponent_3", "team_race.select", "team_race.start"});
    // No likely round win: go back to the team with the most marks.
    CHECK(PlayOpponents(module, {"XXXXX", "DDXXX", "DXXXX"})
        == Actions{"team_race.open", "team_race.select", "team_race.cancel", "team_race.opponent_2", "team_race.select",
            "team_race.cancel", "team_race.opponent_3", "team_race.select", "team_race.cancel", "team_race.opponent_2",
            "team_race.select", "team_race.start"});
}

TEST_CASE("Unity Cup module races when the round offers one opponent", "[Aoharu]")
{
    AoharuScenarioModule module;
    module.Initialize(ScenarioInitialization{});
    CareerState state;
    const auto act = [&](const CareerObservation& obs) {
        module.OnObserve(state, obs);
        const auto intent = module.GetScreenIntent(state, obs);
        return intent ? intent->customActionName : std::string{"none"};
    };

    SECTION("the confirmation opens straight from the race day")
    {
        module.OnRunStart(state);
        CHECK(act(Screen("aoharu_team_race_day")) == "team_race.open");
        CHECK(act(Confirm("XXXXX")) == "team_race.start");
    }
    SECTION("cards that cannot be selected are skipped")
    {
        module.OnRunStart(state);
        act(Screen("aoharu_team_race_day"));
        CHECK(act(OpponentSelect(1)) == "team_race.select");
        CHECK(act(Confirm("DXXXX")) == "team_race.cancel");
        std::string action;
        for (int i = 0; i < 6 && action != "team_race.select"; ++i)
            action = act(OpponentSelect(1));
        CHECK(action == "team_race.select");
        CHECK(act(Confirm("DXXXX")) == "team_race.start");
    }
    SECTION("a run resumed inside the confirmation compares the teams first")
    {
        module.OnRunStart(state, true);
        CHECK(act(Confirm("XXXXX")) == "team_race.cancel");
        CHECK(act(OpponentSelect(3)) == "team_race.opponent_1");
    }
}

TEST_CASE("Unity Cup module answers only its own screens", "[Aoharu]")
{
    AoharuScenarioModule module;
    module.Initialize(ScenarioInitialization{});
    CareerState state;
    module.OnRunStart(state);

    CHECK_FALSE(module.GetScreenIntent(state, MainObservation(24)).has_value());
    CHECK_FALSE(module.GetScreenIntent(state, Screen("race_day")).has_value());

    const auto open = module.GetScreenIntent(state, Screen("aoharu_team_race_day"));
    REQUIRE(open.has_value());
    CHECK(open->scenarioAction);
    CHECK(open->customActionName == "team_race.open");
    CHECK(module.GetScreenIntent(state, Screen("aoharu_team_race_lineup"))->customActionName == "team_race.results");
    for (const auto* screen : {"aoharu_team_race_finished", "aoharu_team_race_result", "aoharu_team_race_schedule"})
        CHECK(module.GetScreenIntent(state, Screen(screen))->customActionName == "team_race.next");
    CHECK(module.GetScreenIntent(state, Screen("aoharu_team_name"))->customActionName == "team_name.confirm");
}

TEST_CASE("Unity Cup module stops answering a team race screen that never leaves", "[Aoharu]")
{
    AoharuScenarioModule module;
    module.Initialize(ScenarioInitialization{});
    CareerState state;
    module.OnRunStart(state);

    const auto lineup = Screen("aoharu_team_race_lineup");
    int answered = 0;
    for (int i = 0; i < 60; ++i)
        if (module.GetScreenIntent(state, lineup))
            ++answered;
    CHECK(answered == 30);

    // Back on Career Main the limit resets.
    module.OnObserve(state, MainObservation(25));
    CHECK(module.GetScreenIntent(state, lineup).has_value());
}
