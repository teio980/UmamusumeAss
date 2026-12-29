#include <catch2/catch_test_macros.hpp>

#include "UmaAssistantCore/Career/CareerVisualResources.hpp"
#include "UmaAssistantCore/CareerDomain/ActionIntent.hpp"
#include "UmaAssistantCore/CareerDomain/Scenarios/Aoharu/AoharuPolicy.hpp"
#include "UmaAssistantCore/CareerDomain/Scenarios/GrandMasters/GrandMastersPolicy.hpp"
#include "UmaAssistantCore/CareerDomain/Scenarios/Ura/UraSmartTrainingScorer.hpp"
#include "UmaAssistantCore/Common/PathEncoding.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

// Scenario patch rules from docs/scenario-patch-spec.md. Patch packages are
// virtual JSON overrides under resource/hachimi/testpatch/ that reuse the
// real URA templates, so only the composition rules are under test.

namespace
{

using Json = nlohmann::json;
using UmaAssistant::Career::CareerJsonOverride;
using UmaAssistant::Career::CareerRuntimeConfig;
using UmaAssistant::Career::CareerVisualResources;
namespace Aoharu = UmaAssistant::CareerDomain::Aoharu;
namespace GrandMasters = UmaAssistant::CareerDomain::GrandMasters;

std::filesystem::path ResourceRoot()
{
    return UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR) / "resource";
}

std::filesystem::path PatchDirectory()
{
    return ResourceRoot() / "hachimi" / "testpatch";
}

// Templates are resolved from the patch directory to the shared URA files.
constexpr const char* kTemplate = "../career/turn/templates/career_main_goal_details.png";

Json Manifest(Json extra = Json::object())
{
    Json manifest{
        {"schemaVersion", 2},
        {"scenarioId", "testpatch"},
        {"extends", "../ura/manifest.json"},
        {"moduleType", "builtin:ura"},
    };
    manifest.update(extra);
    return manifest;
}

Json Profile(Json extra)
{
    Json profile{{"scenarioId", "testpatch"}, {"screens", Json::array()}};
    profile.update(extra);
    return profile;
}

Json Screen(const std::string& screenId, Json actions = Json::array())
{
    return Json{
        {"screenId", screenId},
        {"recognition", {{"template", kTemplate}, {"priority", 90}}},
        {"actions", std::move(actions)},
    };
}

Json Execution(Json tasks, Json extra = Json::object())
{
    Json execution{
        {"name", "testpatch-execution"},
        {"schemaVersion", 1},
        {"referenceWidth", 900},
        {"referenceHeight", 1600},
        {"tasks", std::move(tasks)},
    };
    execution.update(extra);
    return execution;
}

Json Task()
{
    return Json{{"template", kTemplate}, {"roi", Json::array({0, 0, 900, 1600})}};
}

struct Package
{
    std::vector<CareerJsonOverride> files;

    Package& Add(const std::string& relative, const Json& document)
    {
        files.push_back({UmaAssistant::Paths::ToUtf8(PatchDirectory() / relative), document.dump()});
        return *this;
    }

    [[nodiscard]] CareerVisualResources Load(const std::string& manifest = "testpatch/manifest.json") const
    {
        CareerRuntimeConfig config;
        config.resourceDirectory = ResourceRoot();
        config.manifestPath = "hachimi/" + manifest;
        return CareerVisualResources(config, {}, files);
    }
};

bool HasDiagnostic(const CareerVisualResources& resources, const std::string& text)
{
    const auto& diagnostics = resources.GetLoadDiagnostics();
    return std::any_of(diagnostics.begin(), diagnostics.end(), [&](const std::string& diagnostic) {
        return diagnostic.find(text) != std::string::npos;
    });
}

std::string OriginOf(const CareerVisualResources& resources, const std::string& screenId)
{
    for (const auto& [id, path] : resources.GetScreenOrigins())
        if (id == screenId) return path;
    return {};
}

std::size_t UraScreenCount()
{
    CareerRuntimeConfig config;
    config.resourceDirectory = ResourceRoot();
    return CareerVisualResources(config).GetScreens().size();
}

} // namespace

TEST_CASE("Every scenario skeleton composes onto the URA base package", "[ScenarioPatch]")
{
    for (const auto* scenario : {"aoharu", "climax", "grand_concert", "grand_masters"})
    {
        CAPTURE(scenario);
        CareerRuntimeConfig config;
        config.resourceDirectory = ResourceRoot();
        config.manifestPath = std::string("hachimi/") + scenario + "/manifest.json";
        CareerVisualResources resources(config);
        CAPTURE(resources.GetLoadDiagnostics());
        REQUIRE(resources.IsReady());
        CHECK(resources.GetLoadDiagnostics().empty());
        CHECK(resources.GetScenarioId() == scenario);
        CHECK(resources.GetModuleId() == scenario);
        CHECK(resources.GetScenarioChain() == std::vector<std::string>{"ura", scenario});
        // A patch may add screens but never loses a base screen.
        CHECK(resources.GetScreens().size() >= UraScreenCount());
        CHECK(resources.GetScenarioDocument("definition") != nullptr);
        CHECK(resources.FindAsset(std::string("career.entry.scenario.") + scenario + "_card") != nullptr);
    }
}

TEST_CASE("Grand Masters patches only what differs from URA", "[ScenarioPatch]")
{
    CareerRuntimeConfig config;
    config.resourceDirectory = ResourceRoot();
    config.manifestPath = "hachimi/grand_masters/manifest.json";
    CareerVisualResources resources(config);
    CAPTURE(resources.GetLoadDiagnostics());
    REQUIRE(resources.IsReady());
    CHECK(resources.GetLoadDiagnostics().empty());

    const auto* definition = resources.GetScenarioDocument("definition");
    REQUIRE(definition != nullptr);
    CHECK((*definition)["scenarioId"] == "grand_masters");
    CHECK((*definition)["finalSeries"]["stages"] == Json::array({"grandmasters_final"}));
    // Merge patch keeps the URA keys the patch does not mention.
    CHECK((*definition)["finalSeries"]["entryObjectiveId"] == "career_goals_complete");
    CHECK((*definition)["phases"].size() == 3);
    const auto& yearEnd = (*definition)["yearEndRaces"];
    REQUIRE(yearEnd.size() == GrandMasters::YearEndRaceSchedule().size());
    for (std::size_t i = 0; i < yearEnd.size(); ++i)
    {
        CAPTURE(i);
        const auto& race = GrandMasters::YearEndRaceSchedule()[i];
        CHECK(yearEnd[i]["raceId"] == std::string(race.raceId));
        CHECK(yearEnd[i]["turnIndex"] == race.turnIndex);
        CHECK(yearEnd[i]["targetInsightLevel"] == race.targetInsightLevel);
    }
    const auto& wisdom = (*definition)["divineWisdom"];
    CHECK(wisdom["fragmentsPerWisdom"] == GrandMasters::kFragmentsPerWisdom);
    CHECK(wisdom["maxInsightLevel"] == GrandMasters::kMaxInsightLevel);
    REQUIRE(wisdom["goddesses"].size() == GrandMasters::kGoddesses.size());
    for (const auto goddess : GrandMasters::kGoddesses)
        CHECK(wisdom["goddesses"][static_cast<std::size_t>(goddess)]["goddessId"]
            == std::string(GrandMasters::GoddessName(goddess)));

    const auto ids = [&](const char* document, const char* items, const char* key) {
        std::vector<std::string> result;
        for (const auto& item : resources.GetScenarioDocument(document)->at(items))
            result.push_back(item[key].get<std::string>());
        return result;
    };
    const auto has = [](const std::vector<std::string>& list, const std::string& id) {
        return std::find(list.begin(), list.end(), id) != list.end();
    };
    const auto races = ids("races", "races", "raceId");
    for (const auto* id : {"junior_debut", "arima_kinen_goal", "gm_growth_race", "gm_wbc", "gm_swbc", "grandmasters"})
    {
        CAPTURE(id);
        CHECK(has(races, id));
    }
    CHECK_FALSE(has(races, "ura_finale_qualifier"));
    CHECK_FALSE(has(races, "ura_finale_finals"));

    const auto objectives = ids("objectives", "objectives", "objectiveId");
    CHECK(objectives.front() == "debut_race");
    CHECK(has(objectives, "grandmasters_final"));
    CHECK_FALSE(has(objectives, "ura_finale_semifinal"));
    const auto& chain = resources.GetScenarioDocument("objectives")->at("objectives");
    const auto goalsComplete = std::find_if(chain.begin(), chain.end(), [](const Json& objective) {
        return objective["objectiveId"] == "career_goals_complete";
    });
    REQUIRE(goalsComplete != chain.end());
    CHECK((*goalsComplete)["nextObjectiveId"] == "grandmasters_final");

    const auto events = ids("events", "events", "eventId");
    CHECK(has(events, "acupuncturist_no_worries"));
    CHECK(has(events, "gm_those_who_ran_before"));
    CHECK_FALSE(has(events, "ura_entry"));

    // career_main keeps the URA recognition; only its OCR regions move.
    CHECK(OriginOf(resources, "career_main").find("grand_masters") == std::string::npos);
    const auto* main = resources.FindScreen("career_main");
    REQUIRE(main != nullptr);
    const auto turns = std::find_if(main->ocrRegions.begin(), main->ocrRegions.end(),
        [](const auto& region) { return region.semanticId == "objective.turns_left"; });
    REQUIRE(turns != main->ocrRegions.end());
    CHECK(turns->roi.y == 78);
    CHECK(resources.FindRegion("career.infirmary.button")->at("roi")[0] == 63);
}

TEST_CASE("Grand Concert drops the URA finale and ends after the goal chain", "[ScenarioPatch]")
{
    CareerRuntimeConfig config;
    config.resourceDirectory = ResourceRoot();
    config.manifestPath = "hachimi/grand_concert/manifest.json";
    CareerVisualResources resources(config);
    CAPTURE(resources.GetLoadDiagnostics());
    REQUIRE(resources.IsReady());
    CHECK(resources.GetLoadDiagnostics().empty());

    const auto* definition = resources.GetScenarioDocument("definition");
    REQUIRE(definition != nullptr);
    CHECK((*definition)["scenarioId"] == "grand_concert");
    CHECK((*definition)["finalSeries"]["stages"].empty());
    CHECK((*definition)["concerts"].size() == 5);
    CHECK((*definition)["statCaps"]["speed"] == 1600);

    const auto ids = [&](const char* document, const char* items, const char* key) {
        std::vector<std::string> result;
        for (const auto& item : resources.GetScenarioDocument(document)->at(items))
            result.push_back(item[key].get<std::string>());
        return result;
    };
    const auto has = [](const std::vector<std::string>& list, const std::string& id) {
        return std::find(list.begin(), list.end(), id) != list.end();
    };
    const auto races = ids("races", "races", "raceId");
    CHECK(has(races, "arima_kinen_goal"));
    CHECK_FALSE(has(races, "ura_finale_qualifier"));
    CHECK_FALSE(has(races, "ura_finale_finals"));

    const auto objectives = ids("objectives", "objectives", "objectiveId");
    CHECK(objectives.front() == "debut_race");
    CHECK_FALSE(has(objectives, "ura_finale_semifinal"));
    const auto& chain = resources.GetScenarioDocument("objectives")->at("objectives");
    const auto goalsComplete = std::find_if(chain.begin(), chain.end(), [](const Json& objective) {
        return objective["objectiveId"] == "career_goals_complete";
    });
    REQUIRE(goalsComplete != chain.end());
    CHECK((*goalsComplete)["nextObjectiveId"] == "scenario_complete");

    const auto events = ids("events", "events", "eventId");
    CHECK(has(events, "acupuncturist_no_worries"));
    CHECK_FALSE(has(events, "ura_entry"));
    CHECK_FALSE(has(events, "ura_finals_after"));
}

TEST_CASE("Unity Cup keeps character goals and the URA finale and adds Unity Cup rounds", "[ScenarioPatch]")
{
    CareerRuntimeConfig config;
    config.resourceDirectory = ResourceRoot();
    config.manifestPath = "hachimi/aoharu/manifest.json";
    CareerVisualResources resources(config);
    CAPTURE(resources.GetLoadDiagnostics());
    REQUIRE(resources.IsReady());
    CHECK(resources.GetLoadDiagnostics().empty());
    CHECK(resources.GetModuleId() == "aoharu");
    // Moved top bar and gain row, but the command row is URA's three buttons.
    CHECK(resources.GetLayoutChain() == std::vector<std::string>{"shifted_training_gains", "four_button_main"});
    CHECK(resources.FindRegion("career.infirmary.button")->at("roi")[0] != 63);

    const auto* definition = resources.GetScenarioDocument("definition");
    REQUIRE(definition != nullptr);
    CHECK((*definition)["scenarioId"] == "aoharu");
    // The definition is a merge patch: URA's finale is inherited untouched.
    CHECK((*definition)["finalSeries"]["seriesId"] == "ura_finale");
    CHECK((*definition)["finalSeries"]["stages"]
        == Json::array({"ura_finale_qualifier", "ura_finale_semifinal", "ura_finale_finals"}));
    const auto& rounds = (*definition)["unityCup"]["rounds"];
    REQUIRE(rounds.size() == Aoharu::TeamRaceSchedule().size());
    for (std::size_t i = 0; i < rounds.size(); ++i)
    {
        CAPTURE(i);
        CHECK(rounds[i]["roundId"] == std::string(Aoharu::TeamRaceSchedule()[i].roundId));
        CHECK(rounds[i]["turnIndex"] == Aoharu::TeamRaceSchedule()[i].turnIndex);
    }
    CHECK((*definition)["unityCup"]["winsToTakeRound"] == Aoharu::kWinsToTakeRound);
    CHECK((*definition)["statCaps"]["speed"] == 1300);
    CHECK((*definition)["statCaps"]["wit"] == 1800);

    const auto ids = [&](const char* document, const char* items, const char* key) {
        std::vector<std::string> result;
        for (const auto& item : resources.GetScenarioDocument(document)->at(items))
            result.push_back(item[key].get<std::string>());
        return result;
    };
    const auto has = [](const std::vector<std::string>& list, const std::string& id) {
        return std::find(list.begin(), list.end(), id) != list.end();
    };

    const auto objectives = ids("objectives", "objectives", "objectiveId");
    CHECK(has(objectives, "fans_3000"));
    CHECK(has(objectives, "arima_kinen_goal"));
    CHECK(has(objectives, "ura_finale_finals"));

    const auto events = ids("events", "events", "eventId");
    CHECK(has(events, "ura_entry"));
    CHECK(has(events, "ura_finals_after"));
    CHECK(has(events, "aoharu_tutorial"));
    CHECK(has(events, "aoharu_team_name"));
}

TEST_CASE("Trackblazer replaces character goals with Grade Points and Twinkle Star Climax", "[ScenarioPatch]")
{
    CareerRuntimeConfig config;
    config.resourceDirectory = ResourceRoot();
    config.manifestPath = "hachimi/climax/manifest.json";
    CareerVisualResources resources(config);
    CAPTURE(resources.GetLoadDiagnostics());
    REQUIRE(resources.IsReady());
    CHECK(resources.GetLoadDiagnostics().empty());
    CHECK(resources.GetModuleId() == "climax");
    CHECK(resources.GetLayoutChain() == std::vector<std::string>{"shifted_training_gains", "four_button_command_row"});
    CHECK(resources.FindRegion("career.infirmary.button")->at("roi")[0] == 63);
    const auto* training = resources.FindScreen("training_selection");
    REQUIRE(training != nullptr);
    const auto findOcr = [&](const char* semanticId) {
        return std::find_if(training->ocrRegions.begin(), training->ocrRegions.end(),
            [semanticId](const auto& region) { return region.semanticId == semanticId; });
    };
    const auto speedGain = findOcr("training.speed");
    REQUIRE(speedGain != training->ocrRegions.end());
    CHECK(speedGain->roi.y == 990);
    CHECK(speedGain->roi.height == 50);
    CHECK(speedGain->glyphRedMinimum == 190);
    const auto gainStrip = findOcr("training.gain_strip");
    REQUIRE(gainStrip != training->ocrRegions.end());
    CHECK(gainStrip->roi.y == 990);
    CHECK(gainStrip->roi.height == 50);

    const auto* definition = resources.GetScenarioDocument("definition");
    REQUIRE(definition != nullptr);
    CHECK((*definition)["scenarioId"] == "climax");
    CHECK((*definition)["finalSeries"]["seriesId"] == "twinkle_star_climax");
    CHECK((*definition)["finalSeries"]["stages"] == Json::array({"climax_race_1", "climax_race_2", "climax_race_3"}));
    CHECK((*definition)["finalSeries"]["stageResultPolicy"] == "points_ranking");
    CHECK((*definition)["gradePointGoals"]["stages"].size() == 4);
    CHECK((*definition)["specialShop"]["refreshIntervalTurns"] == 6);
    CHECK((*definition)["statCaps"]["stamina"] == 1900);
    CHECK((*definition)["statCaps"]["wit"] == 1500);

    const auto ids = [&](const char* document, const char* items, const char* key) {
        std::vector<std::string> result;
        for (const auto& item : resources.GetScenarioDocument(document)->at(items))
            result.push_back(item[key].get<std::string>());
        return result;
    };
    const auto has = [](const std::vector<std::string>& list, const std::string& id) {
        return std::find(list.begin(), list.end(), id) != list.end();
    };

    const auto objectives = ids("objectives", "objectives", "objectiveId");
    CHECK(objectives.front() == "debut_race");
    CHECK(has(objectives, "climax_junior_grade_points"));
    CHECK(has(objectives, "climax_classic_grade_points"));
    CHECK(has(objectives, "climax_senior_grade_points"));
    CHECK(has(objectives, "climax_race_1"));
    CHECK(has(objectives, "climax_race_3"));
    CHECK(has(objectives, "scenario_complete"));
    CHECK_FALSE(has(objectives, "fans_3000"));
    CHECK_FALSE(has(objectives, "arima_kinen_goal"));
    CHECK_FALSE(has(objectives, "ura_finale_qualifier"));

    const auto races = ids("races", "races", "raceId");
    CHECK(has(races, "junior_debut"));
    CHECK(has(races, "climax_race_1"));
    CHECK(has(races, "climax_race_2"));
    CHECK(has(races, "climax_race_3"));
    CHECK_FALSE(has(races, "arima_kinen_goal"));
    CHECK_FALSE(has(races, "ura_finale_finals"));

    const auto events = ids("events", "events", "eventId");
    CHECK(has(events, "acupuncturist_no_worries"));
    CHECK(has(events, "climax_tutorial"));
    CHECK(has(events, "climax_entry"));
    CHECK_FALSE(has(events, "ura_entry"));
    CHECK_FALSE(has(events, "ura_finals_after"));
}

TEST_CASE("A scenario patch adds, overrides, removes and extends screens", "[ScenarioPatch]")
{
    Package package;
    package.Add("manifest.json", Manifest({
        {"screens", Json::array({"profile.json"})},
        {"execution", Json::array({"execution.json"})},
        {"resourceCatalog", "catalog.json"},
    }));
    package.Add("profile.json", Profile({
        {"overrides", Json::array({"training_result"})},
        {"removes", Json::array({"goal_not_reached_warning"})},
        {"screens", Json::array({
            Screen("testpatch_team_race", Json::array({Json{{"semanticId", "team.start"}, {"task", "testpatch_start"}}})),
            Screen("training_result", Json::array({Json{{"semanticId", "result.next"}, {"task", "testpatch_start"}}})),
        })},
        {"extendActions", Json::array({Json{
            {"screenId", "career_main"},
            {"actions", Json::array({Json{{"semanticId", "action.team_race"}, {"task", "testpatch_start"}}})},
        }})},
        {"extendOcrRegions", Json::array({Json{
            {"screenId", "career_main"},
            {"ocrRegions", Json::array({
                Json{{"semanticId", "objective.title"}, {"bounds", {{"x", 1}, {"y", 2}, {"width", 3}, {"height", 4}}}},
                Json{{"semanticId", "testpatch.gauge"}, {"bounds", {{"x", 5}, {"y", 6}, {"width", 7}, {"height", 8}}}},
            })},
        }})},
        {"extendTemplates", Json::array({Json{
            {"screenId", "career_main"},
            {"templates", Json::array({kTemplate})},
        }})},
        {"scenarioSelection", {{"maxAdvanceAttempts", 9}}},
    }));
    package.Add("execution.json", Execution(
        {{"testpatch_start", Task()}, {"career_main_goal_details", Task()}},
        {{"overrides", Json::array({"career_main_goal_details"})}}));
    package.Add("catalog.json", Json{
        {"schemaVersion", 1},
        {"assets", {{"career.testpatch.badge", {{"path", kTemplate}}}}},
    });

    const auto resources = package.Load();
    CAPTURE(resources.GetLoadDiagnostics());
    REQUIRE(resources.IsReady());
    CHECK(resources.GetLoadDiagnostics().empty());
    CHECK(resources.GetScenarioChain() == std::vector<std::string>{"ura", "testpatch"});

    const auto patchProfile = UmaAssistant::Paths::ToUtf8(PatchDirectory() / "profile.json");
    REQUIRE(resources.FindScreen("testpatch_team_race"));
    CHECK(OriginOf(resources, "testpatch_team_race") == patchProfile);
    CHECK(OriginOf(resources, "training_result") == patchProfile);
    CHECK(resources.FindAction("training_result", "result.next")->taskName == "testpatch_start");
    CHECK(resources.FindScreen("goal_not_reached_warning") == nullptr);
    CHECK(resources.GetScreens().size() == UraScreenCount());

    // extendActions keeps the base screen and its existing actions.
    CHECK(OriginOf(resources, "career_main") != patchProfile);
    const auto* teamRace = resources.FindAction("career_main", "action.team_race");
    REQUIRE(teamRace);
    CHECK(teamRace->valid);
    CHECK(resources.FindAction("career_main", "action.training"));

    // extendOcrRegions replaces a region by semanticId and appends new ones.
    const auto* main = resources.FindScreen("career_main");
    REQUIRE(main != nullptr);
    const auto region = [&](const std::string& id) {
        return std::find_if(main->ocrRegions.begin(), main->ocrRegions.end(),
            [&](const auto& item) { return item.semanticId == id; });
    };
    REQUIRE(region("objective.title") != main->ocrRegions.end());
    CHECK(region("objective.title")->roi.x == 1);
    CHECK(region("testpatch.gauge") != main->ocrRegions.end());
    CHECK(region("objective.turns_left") != main->ocrRegions.end());

    // extendTemplates adds an alternative header, resolved from the patch file,
    // and keeps the base template first.
    REQUIRE(main->templates.size() == 2);
    CHECK(main->templates.front().path.find("career_main_header.png") != std::string::npos);
    CHECK(std::filesystem::equivalent(UmaAssistant::Paths::FromUtf8(main->templates.back().path),
        ResourceRoot() / "hachimi/career/turn/templates/career_main_goal_details.png"));
    CHECK(main->templates.back().roi.has_value());

    const auto* overridden = resources.FindExecutionTask("career_main_goal_details");
    REQUIRE(overridden);
    CHECK(overridden->roi.has_value());
    CHECK((*overridden->roi)[2] == 900);
    CHECK(resources.FindAsset("career.testpatch.badge"));
    CHECK(resources.FindAsset("career.entry.scenario.ura_card"));
    CHECK(resources.GetProfileOptions()["scenarioSelection"]["maxAdvanceAttempts"] == 9);
    CHECK(resources.GetProfileOptions()["scenarioSelection"]["scenarios"].size() == 5);
}

TEST_CASE("A scenario patch must declare every replacement", "[ScenarioPatch]")
{
    SECTION("an undeclared screen with a base id")
    {
        Package package;
        package.Add("manifest.json", Manifest({{"screens", Json::array({"profile.json"})}}));
        package.Add("profile.json", Profile({{"screens", Json::array({Screen("training_result")})}}));
        const auto resources = package.Load();
        CHECK_FALSE(resources.IsReady());
        CHECK(HasDiagnostic(resources, "Duplicate screen id across career profiles: training_result"));
    }
    SECTION("an override of a screen the base does not define")
    {
        Package package;
        package.Add("manifest.json", Manifest({{"screens", Json::array({"profile.json"})}}));
        package.Add("profile.json", Profile({
            {"overrides", Json::array({"no_such_screen"})},
            {"screens", Json::array({Screen("no_such_screen")})},
        }));
        CHECK(HasDiagnostic(package.Load(), "in overrides but the base does not define it"));
    }
    SECTION("removing a screen the base does not define")
    {
        Package package;
        package.Add("manifest.json", Manifest({{"screens", Json::array({"profile.json"})}}));
        package.Add("profile.json", Profile({{"removes", Json::array({"no_such_screen"})}}));
        CHECK(HasDiagnostic(package.Load(), "removes a screen the base does not define"));
    }
    SECTION("a patch profile claiming the base scenario id")
    {
        Package package;
        package.Add("manifest.json", Manifest({{"screens", Json::array({"profile.json"})}}));
        package.Add("profile.json", Json{{"scenarioId", "ura"}, {"screens", Json::array()}});
        CHECK(HasDiagnostic(package.Load(), "scenarioId does not match manifest"));
    }
    SECTION("an undeclared execution task with a base name")
    {
        Package package;
        package.Add("manifest.json", Manifest({{"execution", Json::array({"execution.json"})}}));
        package.Add("execution.json", Execution({{"career_main_goal_details", Task()}}));
        CHECK(HasDiagnostic(package.Load(), "Duplicate task name across career execution fragments"));
    }
    SECTION("an undeclared catalog asset with a base id")
    {
        Package package;
        package.Add("manifest.json", Manifest({{"resourceCatalog", "catalog.json"}}));
        package.Add("catalog.json", Json{
            {"schemaVersion", 1},
            {"assets", {{"career.entry.scenario.ura_card", {{"path", kTemplate}}}}},
        });
        CHECK(HasDiagnostic(package.Load(), "without listing it in overrides"));
    }
    SECTION("an extends cycle")
    {
        Package package;
        package.Add("manifest.json", Manifest({{"extends", "manifest.json"}}));
        CHECK(HasDiagnostic(package.Load(), "extends chain has a cycle"));
    }
}

TEST_CASE("Grand Masters and Grand Concert share the four-button Career Main layout", "[ScenarioPatch]")
{
    for (const auto* scenario : {"grand_masters", "grand_concert"})
    {
        CAPTURE(scenario);
        CareerRuntimeConfig config;
        config.resourceDirectory = ResourceRoot();
        config.manifestPath = std::string("hachimi/") + scenario + "/manifest.json";
        CareerVisualResources resources(config);
        CAPTURE(resources.GetLoadDiagnostics());
        REQUIRE(resources.IsReady());
        CHECK(resources.GetLoadDiagnostics().empty());
        // The layout is not a scenario: the chain still names only scenarios.
        CHECK(resources.GetScenarioChain() == std::vector<std::string>{"ura", scenario});
        CHECK(resources.GetLayoutChain() == std::vector<std::string>{"shifted_training_gains", "four_button_command_row", "four_button_main"});
        CHECK(resources.FindRegion("career.infirmary.button")->at("roi")[0] == 63);
        const auto* main = resources.FindScreen("career_main");
        REQUIRE(main != nullptr);
        const auto turns = std::find_if(main->ocrRegions.begin(), main->ocrRegions.end(),
            [](const auto& region) { return region.semanticId == "objective.turns_left"; });
        REQUIRE(turns != main->ocrRegions.end());
        CHECK(turns->roi.y == 78);
    }
}

TEST_CASE("A shared layout composes below the scenario that lists it", "[ScenarioPatch]")
{
    const auto layoutProfile = [](const std::string& owner, const std::string& id) {
        return Json{
            {owner, id},
            {"screens", Json::array()},
            {"extendOcrRegions", Json::array({Json{
                {"screenId", "career_main"},
                {"ocrRegions", Json::array({
                    Json{{"semanticId", "objective.title"}, {"bounds", {{"x", 1}, {"y", 2}, {"width", 3}, {"height", 4}}}},
                    Json{{"semanticId", "scenario.phase"}, {"bounds", {{"x", 5}, {"y", 6}, {"width", 7}, {"height", 8}}}},
                })},
            }})},
        };
    };
    const Json layout{
        {"schemaVersion", 1},
        {"layoutId", "testlayout"},
        {"screens", Json::array({"profile.json"})},
        {"execution", Json::array({"execution.json"})},
    };
    const auto layoutExecution = Execution(
        {{"career_main_goal_details", Task()}}, {{"overrides", Json::array({"career_main_goal_details"})}});

    SECTION("layout patches apply first and the scenario patch wins")
    {
        Package package;
        package.Add("manifest.json", Manifest({
            {"layouts", Json::array({"layout/layout.json"})},
            {"screens", Json::array({"profile.json"})},
        }));
        package.Add("layout/layout.json", layout);
        package.Add("layout/profile.json", layoutProfile("layoutId", "testlayout"));
        package.Add("layout/execution.json", layoutExecution);
        package.Add("profile.json", Profile({{"extendOcrRegions", Json::array({Json{
            {"screenId", "career_main"},
            {"ocrRegions", Json::array({
                Json{{"semanticId", "scenario.phase"}, {"bounds", {{"x", 9}, {"y", 9}, {"width", 9}, {"height", 9}}}},
            })},
        }})}}));

        const auto resources = package.Load();
        CAPTURE(resources.GetLoadDiagnostics());
        REQUIRE(resources.IsReady());
        CHECK(resources.GetLoadDiagnostics().empty());
        CHECK(resources.GetScenarioChain() == std::vector<std::string>{"ura", "testpatch"});
        CHECK(resources.GetLayoutChain() == std::vector<std::string>{"testlayout"});
        const auto* main = resources.FindScreen("career_main");
        REQUIRE(main != nullptr);
        const auto region = [&](const char* id) {
            return std::find_if(main->ocrRegions.begin(), main->ocrRegions.end(),
                [&](const auto& item) { return item.semanticId == id; });
        };
        REQUIRE(region("objective.title") != main->ocrRegions.end());
        CHECK(region("objective.title")->roi.x == 1);
        REQUIRE(region("scenario.phase") != main->ocrRegions.end());
        CHECK(region("scenario.phase")->roi.x == 9);
    }

    SECTION("a layout profile names its layoutId, not the scenario")
    {
        Package package;
        package.Add("manifest.json", Manifest({{"layouts", Json::array({"layout/layout.json"})}}));
        package.Add("layout/layout.json", layout);
        package.Add("layout/profile.json", layoutProfile("scenarioId", "testpatch"));
        package.Add("layout/execution.json", layoutExecution);
        const auto resources = package.Load();
        CHECK(HasDiagnostic(resources, "layoutId does not match"));
    }

    SECTION("a layout cannot carry scenario documents")
    {
        Package package;
        package.Add("manifest.json", Manifest({{"layouts", Json::array({"layout/layout.json"})}}));
        auto withDefinition = layout;
        withDefinition["definition"] = "scenario.json";
        package.Add("layout/layout.json", withDefinition);
        const auto resources = package.Load();
        CHECK(HasDiagnostic(resources, "Career layout may only declare"));
    }

    SECTION("a layout is listed once")
    {
        Package package;
        package.Add("manifest.json", Manifest({{"layouts", Json::array({"layout/layout.json", "layout/layout.json"})}}));
        package.Add("layout/layout.json", layout);
        package.Add("layout/profile.json", layoutProfile("layoutId", "testlayout"));
        package.Add("layout/execution.json", layoutExecution);
        const auto resources = package.Load();
        CHECK(HasDiagnostic(resources, "listed more than once"));
    }
}

TEST_CASE("Scenario documents merge by id and the definition is a merge patch", "[ScenarioPatch]")
{
    CareerRuntimeConfig config;
    config.resourceDirectory = ResourceRoot();
    const CareerVisualResources base(config);
    const auto baseEvents = base.GetScenarioDocument("events")->at("events").size();
    const auto baseObjectives = base.GetScenarioDocument("objectives")->at("objectives");

    Package package;
    package.Add("manifest.json", Manifest({
        {"events", "events.json"}, {"objectives", "objectives.json"}, {"definition", "definition.json"}}));
    package.Add("events.json", Json{
        {"scenarioId", "testpatch"},
        {"events", Json::array({
            Json{{"eventId", "ura_entry"}, {"title", "Patched entry"}},
            Json{{"eventId", "testpatch_only"}, {"title", "Patch event"}},
        })},
    });
    package.Add("objectives.json", Json{
        {"scenarioId", "testpatch"},
        {"removes", Json::array({"ura_finale_semifinal"})},
        {"objectives", Json::array({Json{{"objectiveId", "testpatch_goal"}, {"kind", "fans"}}})},
    });
    package.Add("definition.json", Json{
        {"scenarioId", "testpatch"},
        {"finalSeries", {{"stages", Json::array({"testpatch_final"})}}},
    });

    const auto resources = package.Load();
    CAPTURE(resources.GetLoadDiagnostics());
    REQUIRE(resources.IsReady());

    const auto& events = resources.GetScenarioDocument("events")->at("events");
    CHECK(events.size() == baseEvents + 1);
    const auto entry = std::find_if(events.begin(), events.end(), [](const Json& event) {
        return event.value("eventId", std::string{}) == "ura_entry";
    });
    REQUIRE(entry != events.end());
    CHECK((*entry)["title"] == "Patched entry");
    // A replaced item keeps its base position.
    CHECK(std::distance(events.begin(), entry) == 1);

    const auto& objectives = resources.GetScenarioDocument("objectives")->at("objectives");
    CHECK(objectives.size() == baseObjectives.size());
    CHECK(objectives.front() == baseObjectives.front());
    CHECK(objectives.back()["objectiveId"] == "testpatch_goal");
    CHECK((*resources.GetScenarioDocument("objectives"))["scenarioId"] == "testpatch");

    const auto& definition = *resources.GetScenarioDocument("definition");
    CHECK(definition["finalSeries"]["stages"] == Json::array({"testpatch_final"}));
    CHECK(definition["finalSeries"]["seriesId"] == "ura_finale");
    CHECK(definition["displayName"] == "URA Finale");

    CHECK((*resources.GetScenarioDocument("races"))["scenarioId"] == "ura");
}

TEST_CASE("Scenario document patches reject unknown removals and items without ids", "[ScenarioPatch]")
{
    SECTION("removing an unknown race")
    {
        Package package;
        package.Add("manifest.json", Manifest({{"races", "races.json"}}));
        package.Add("races.json", Json{{"scenarioId", "testpatch"}, {"removes", Json::array({"no_such_race"})}});
        CHECK(HasDiagnostic(package.Load(), "removes an item the base does not define"));
    }
    SECTION("an objective without an id")
    {
        Package package;
        package.Add("manifest.json", Manifest({{"objectives", "objectives.json"}}));
        package.Add("objectives.json", Json{{"scenarioId", "testpatch"},
            {"objectives", Json::array({Json{{"kind", "fans"}}})}});
        CHECK(HasDiagnostic(package.Load(), "has an item without a string objectiveId"));
    }
    SECTION("an OCR region extension without a semanticId")
    {
        Package package;
        package.Add("manifest.json", Manifest({{"screens", Json::array({"profile.json"})}}));
        package.Add("profile.json", Profile({{"extendOcrRegions", Json::array({Json{
            {"screenId", "career_main"}, {"ocrRegions", Json::array({Json{{"bounds", Json::object()}}})}}})}}));
        CHECK(HasDiagnostic(package.Load(), "extendOcrRegions entry needs a semanticId"));
    }
    SECTION("extendTemplates needs an existing screen and template paths")
    {
        Package package;
        package.Add("manifest.json", Manifest({{"screens", Json::array({"profile.json"})}}));
        package.Add("profile.json", Profile({{"extendTemplates", Json::array({Json{
            {"screenId", "career_main"}, {"templates", Json::array()}}})}}));
        CHECK(HasDiagnostic(package.Load(), "extendTemplates needs an existing screenId"));
    }
}

TEST_CASE("Scenario training bonus and scenario actions reach the shared runtime", "[ScenarioPatch]")
{
    using namespace UmaAssistant::CareerDomain;
    Ura::TrainingCandidate candidate;
    candidate.trainingType = "speed";
    candidate.speedGain = 10;
    candidate.staminaGain = 0;
    candidate.powerGain = 5;
    candidate.gutsGain = 0;
    candidate.witGain = 0;
    candidate.skillPointGain = 2;
    candidate.failureRatePercent = 0;
    const auto plain = Ura::UraSmartTrainingScorer::Score(candidate, Ura::RaceDistanceBand::Mile, "senior", 80);
    candidate.scenarioScoreBonus = 7.5;
    const auto patched = Ura::UraSmartTrainingScorer::Score(candidate, Ura::RaceDistanceBand::Mile, "senior", 80);
    REQUIRE_FALSE(plain.IsExcluded());
    CHECK(patched.scenarioBonus == 7.5);
    CHECK(patched.totalScore == plain.totalScore + 7.5);

    const auto intent = ActionIntent::MakeScenarioAction("team.start", "Start the team race.");
    CHECK(intent.kind == ActionIntentKind::Custom);
    CHECK(intent.scenarioAction);
    CHECK(intent.customActionName == "team.start");
    CHECK_FALSE(ActionIntent::MakeAdvance().scenarioAction);
}
