#include <catch2/catch_test_macros.hpp>

#include "UmaAssistantCore/Career/Scenarios/BuiltinScenarios.hpp"
#include "UmaAssistantCore/CareerDomain/Scenarios/Aoharu/AoharuPolicy.hpp"
#include "UmaAssistantCore/CareerDomain/Scenarios/Aoharu/AoharuScenarioModule.hpp"

#include <optional>
#include <string>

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

    SetTurn(state, 24);
    auto result = Screen("aoharu_team_race_result");
    result.scenarioFlags["team_won"] = true;
    module.OnObserve(state, result);
    module.OnObserve(state, result);
    CHECK(module.RoundsWon() == 1);
    CHECK(module.RoundsLost() == 0);

    SetTurn(state, 36);
    result.scenarioFlags["team_won"] = false;
    result.scenarioFlags["team_lost"] = true;
    module.OnObserve(state, result);
    CHECK(module.RoundsWon() == 1);
    CHECK(module.RoundsLost() == 1);

    // Neither or both flags: not counted.
    SetTurn(state, 48);
    result.scenarioFlags["team_won"] = true;
    module.OnObserve(state, result);
    CHECK(module.RoundsWon() == 1);
    CHECK(module.RoundsLost() == 1);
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

    auto select = Screen("aoharu_opponent_select");
    select.scenarioValues["opponent_1_favorable"] = ObservedValue<int>::Make(2, 0.95, ObservationSource::Ocr);
    select.scenarioValues["opponent_2_favorable"] = ObservedValue<int>::Make(4, 0.95, ObservationSource::Ocr);
    select.scenarioValues["opponent_3_favorable"] = ObservedValue<int>::Make(5, 0.95, ObservationSource::Ocr);
    const auto pick = module.GetScreenIntent(state, select);
    REQUIRE(pick.has_value());
    CHECK(pick->customActionName == "team_race.opponent_2");

    CHECK(module.GetScreenIntent(state, Screen("aoharu_team_race_confirm"))->customActionName == "team_race.start");
    CHECK(module.GetScreenIntent(state, Screen("aoharu_team_race_playback"))->customActionName == "team_race.skip");
    CHECK(module.GetScreenIntent(state, Screen("aoharu_team_race_result"))->customActionName == "team_race.next");
    CHECK(module.GetScreenIntent(state, Screen("aoharu_team_name"))->customActionName == "team_name.confirm");
}

TEST_CASE("Unity Cup module stops answering a team race screen that never leaves", "[Aoharu]")
{
    AoharuScenarioModule module;
    module.Initialize(ScenarioInitialization{});
    CareerState state;
    module.OnRunStart(state);

    const auto playback = Screen("aoharu_team_race_playback");
    int answered = 0;
    for (int i = 0; i < 30; ++i)
        if (module.GetScreenIntent(state, playback))
            ++answered;
    CHECK(answered == 12);

    // Back on Career Main the limit resets.
    module.OnObserve(state, MainObservation(25));
    CHECK(module.GetScreenIntent(state, playback).has_value());
}
