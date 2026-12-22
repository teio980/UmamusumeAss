#include <catch2/catch_test_macros.hpp>

#include "UmaAssistantCore/CareerDomain/Scenarios/GrandConcert/GrandConcertLessonPolicy.hpp"
#include "UmaAssistantCore/CareerDomain/Scenarios/GrandConcert/GrandConcertScenarioModule.hpp"
#include "UmaAssistantCore/Career/Scenarios/BuiltinScenarios.hpp"
#include "UmaAssistantCore/Career/CareerTrainingFlowRegistry.hpp"

#include <optional>
#include <string>

using namespace UmaAssistant::CareerDomain;
using namespace UmaAssistant::CareerDomain::GrandConcert;

namespace
{

LessonCard Song(int slot, std::string title, PerformancePoints cost)
{
    return LessonCard{slot, std::move(title), true, {}, cost};
}

LessonCard Technique(int slot, std::string title, std::string effect, PerformancePoints cost)
{
    return LessonCard{slot, std::move(title), false, std::move(effect), cost};
}

} // namespace

TEST_CASE("Grand Concert song titles map to the guide tiers", "[GrandConcert][Lessons]")
{
    CHECK(ClassifySong("Believe in Miracles!") == SongTier::High);
    CHECK(ClassifySong("Hey, Guess What!") == SongTier::Low);
    CHECK(ClassifySong("Ring Ring Diary") == SongTier::Low);
    CHECK(ClassifySong("Full Speed Ahead! Umadol Power☆") == SongTier::Great);
    CHECK(ClassifySong("PRESENT MARCH♪") == SongTier::Great);
    CHECK(ClassifySong("Some Future Song") == SongTier::Unknown);
    CHECK(ClassifySong("Go") == SongTier::Unknown);
}

TEST_CASE("Grand Concert Performance Points parse as five numbers", "[GrandConcert][Lessons]")
{
    CHECK(ParsePoints("Da 142 Pa 4 Vo 33 Vi 47 Co 35") == PerformancePoints{142, 4, 33, 47, 35});
    CHECK(ParsePoints("Da142 Pa 0 Vo 0 Vi15 Co 0") == PerformancePoints{142, 0, 0, 15, 0});
    CHECK_FALSE(ParsePoints("Da 142 Pa Vo 33 Vi 47 Co 35").has_value());
    CHECK(CanAfford({10, 0, 0, 0, 0}, {10, 0, 0, 0, 0}));
    CHECK_FALSE(CanAfford({142, 4, 33, 47, 35}, {0, 21, 0, 0, 21}));
}

TEST_CASE("Grand Concert lessons buy the best affordable technique", "[GrandConcert][Lessons]")
{
    LessonShop shop;
    shop.points = PerformancePoints{142, 20, 33, 47, 35};
    shop.cards = {
        Technique(1, "Group Lesson Basics", "Skill Hint Lvl +1 (Late Surger)", {0, 0, 0, 15, 0}),
        Technique(2, "Dance Step Basics", "Speed +5", {10, 0, 0, 0, 0}),
        Technique(3, "Facial-Slimming Massage", "Energy +20", {0, 0, 0, 0, 25}),
    };
    LessonContext context;
    context.energy = 80;
    CHECK(DecideLesson(shop, context).slot == std::optional<int>{2});

    // Tired: the Energy technique saves a Rest turn.
    context.energy = 40;
    CHECK(DecideLesson(shop, context).slot == std::optional<int>{3});

    // Nothing affordable: leave.
    shop.points = PerformancePoints{0, 0, 0, 0, 0};
    CHECK_FALSE(DecideLesson(shop, context).slot.has_value());
}

TEST_CASE("Grand Concert lessons save points for a wanted song", "[GrandConcert][Lessons]")
{
    // The live shop of 2026-12-15: learning any card discards the other two.
    LessonShop shop;
    shop.points = PerformancePoints{142, 4, 33, 47, 35};
    shop.cards = {
        Song(1, "Hey, Guess What!", {42, 0, 0, 21, 0}),
        Song(2, "Ring Ring Diary", {0, 21, 0, 21, 0}),
        Song(3, "Believe in Miracles!", {0, 21, 0, 0, 21}),
    };
    LessonContext context;

    // Fewer than three songs this concert: any song counts toward Great Success, but the
    // affordable Low song is far below the High one, so schedule the High one and save for it.
    auto decision = DecideLesson(shop, context);
    CHECK(decision.slot == std::optional<int>{3});
    CHECK(decision.schedule);
    CHECK(decision.reason.find("Believe in Miracles!") != std::string::npos);

    // Already scheduled: nothing to do until the points are there.
    shop.cards[2].scheduled = true;
    decision = DecideLesson(shop, context);
    CHECK_FALSE(decision.slot.has_value());

    // Once Passion is enough, the High song is learned.
    shop.points = PerformancePoints{142, 21, 33, 47, 35};
    decision = DecideLesson(shop, context);
    CHECK(decision.slot == std::optional<int>{3});
    CHECK_FALSE(decision.schedule);

    // After four songs only High songs are wanted; Low ones are saved for after the concert.
    context.songsThisWindow = 4;
    shop.cards.pop_back();
    CHECK_FALSE(DecideLesson(shop, context).slot.has_value());
}

TEST_CASE("Grand Concert lessons buy a near-best song instead of waiting", "[GrandConcert][Lessons]")
{
    LessonShop shop;
    shop.points = PerformancePoints{60, 0, 0, 30, 0};
    shop.cards = {
        Song(1, "Full Speed Ahead! Umadol Power", {32, 0, 0, 12, 0}),   // Great, affordable
        Song(2, "Our Blue Bird Days", {21, 0, 0, 42, 0}),               // High, not affordable
    };
    CHECK(DecideLesson(shop, LessonContext{}).slot == std::optional<int>{1});
}

TEST_CASE("Grand Concert lessons skip a card that proved unaffordable", "[GrandConcert][Lessons]")
{
    LessonShop shop;
    shop.points = PerformancePoints{100, 100, 100, 100, 100};
    shop.cards = {
        Technique(1, "Dance Step Basics", "Speed +5", {10, 0, 0, 0, 0}),
        Technique(2, "Flexibility Basics", "Guts +4 Wit +4", {0, 0, 0, 8, 8}),
    };
    LessonContext context;
    context.energy = 90;
    CHECK(DecideLesson(shop, context).slot == std::optional<int>{2});
    context.blockedTitles = {"Flexibility Basics"};
    CHECK(DecideLesson(shop, context).slot == std::optional<int>{1});
}

TEST_CASE("Grand Concert module opens Lessons once per turn and counts songs", "[GrandConcert][Lessons]")
{
    GrandConcertScenarioModule module;
    CareerState state;
    module.OnRunStart(state);

    CareerObservation main;
    main.screenId = "career_main";
    main.scenarioFlags["lessons_button"] = false; // "?" before turn 5
    CHECK_FALSE(module.GetScreenIntent(state, main).has_value());

    main.scenarioFlags["lessons_button"] = true;
    // No "!" badge: nothing learnable, no visit.
    CHECK_FALSE(module.GetScreenIntent(state, main).has_value());
    // A scheduled song still short of points: keep saving, no visit.
    main.scenarioFlags["lessons_badge"] = true;
    main.scenarioFlags["points_short"] = true;
    CHECK_FALSE(module.GetScreenIntent(state, main).has_value());
    main.scenarioFlags["points_short"] = false;
    auto intent = module.GetScreenIntent(state, main);
    REQUIRE(intent.has_value());
    CHECK(intent->customActionName == "action.lessons");

    CareerObservation shop;
    shop.screenId = "grand_concert_lessons";
    shop.scenarioTexts = {
        {"lesson_card_1_title", "Hey, Guess What!"}, {"lesson_card_1_type", "Song"},
        {"lesson_card_1_cost", "Da 42 Pa 0 Vo 0 Vi 21 Co 0"},
        {"lesson_card_3_title", "Believe in Miracles!"}, {"lesson_card_3_type", "Song"},
        {"lesson_card_3_cost", "Da 0 Pa 21 Vo 0 Vi 0 Co 21"},
    };
    const PerformancePoints points{142, 21, 33, 47, 35};
    for (std::size_t i = 0; i < points.size(); ++i)
        shop.scenarioValues["lesson_point_" + std::to_string(i + 1)] = ObservedValue<int>::Make(points[i]);
    module.OnObserve(state, shop);
    intent = module.GetScreenIntent(state, shop);
    REQUIRE(intent.has_value());
    CHECK(intent->customActionName == "lessons.card_3");

    CareerObservation confirm;
    confirm.screenId = "grand_concert_lesson_confirmation";
    confirm.scenarioTexts["lesson_title"] = "Believe in Miracles!";
    intent = module.GetScreenIntent(state, confirm);
    REQUIRE(intent.has_value());
    CHECK(intent->customActionName == "lesson.learn");
    module.OnTurnActionSubmitted(state, *intent, confirm);
    CHECK(module.SongsThisWindow() == 1);

    // A confirmation for some other lesson is cancelled.
    confirm.scenarioTexts["lesson_title"] = "Ring Ring Diary";
    CHECK(module.GetScreenIntent(state, confirm)->customActionName == "lesson.cancel");

    // Visited: Career Main goes on to its turn action until the turn is spent.
    CHECK_FALSE(module.GetScreenIntent(state, main).has_value());
    module.OnTurnActionSubmitted(state, ActionIntent::MakeRest(), CareerObservation{});
    CHECK(module.GetScreenIntent(state, main).has_value());

    // A Concert day checks the shop before starting, then starts.
    CareerObservation day;
    day.screenId = "grand_concert_concert_day";
    CHECK(module.GetScreenIntent(state, day)->customActionName == "concert.open");
    day.scenarioFlags["lessons_badge"] = true;
    CHECK(module.GetScreenIntent(state, day)->customActionName == "concert.lessons");
    module.OnObserve(state, shop);
    CHECK(module.GetScreenIntent(state, day)->customActionName == "concert.open");

    // The concert result starts a new song window.
    CareerObservation result;
    result.screenId = "grand_concert_concert_result";
    module.OnObserve(state, result);
    CHECK(module.SongsThisWindow() == 0);
}

TEST_CASE("Grand Concert is a built-in module with URA training", "[GrandConcert][Lessons]")
{
    UmaAssistant::Career::RegisterBuiltinScenarioModules();
    auto const module = ScenarioRegistry::Instance().CreateModule("grand_concert");
    REQUIRE(module != nullptr);
    CHECK(module->GetScenarioId() == "grand_concert");
    UmaAssistant::Career::CareerTrainingFlowRegistry flows;
    UmaAssistant::Career::RegisterBuiltinTrainingFlows(flows);
    CHECK(flows.Create("grand_concert", nullptr) != nullptr);
}

TEST_CASE("Grand Concert module schedules a wanted song it cannot afford", "[GrandConcert][Lessons]")
{
    GrandConcertScenarioModule module;
    CareerState state;
    module.OnRunStart(state);
    CareerObservation shop;
    shop.screenId = "grand_concert_lessons";
    shop.scenarioTexts = {
        {"lesson_card_1_title", "Hey, Guess What!"}, {"lesson_card_1_type", "Song"},
        {"lesson_card_2_title", "Ring Ring Diary"}, {"lesson_card_2_type", "Song"},
        {"lesson_card_3_title", "Believe in Miracles!"}, {"lesson_card_3_type", "Song"},
    };
    shop.scenarioFlags = {{"lesson_card_1_learnable", true}, {"lesson_card_2_learnable", false}, {"lesson_card_3_learnable", false}};
    module.OnObserve(state, shop);
    auto intent = module.GetScreenIntent(state, shop);
    REQUIRE(intent.has_value());
    CHECK(intent->customActionName == "lessons.card_3");

    CareerObservation schedule;
    schedule.screenId = "grand_concert_lesson_schedule";
    schedule.scenarioTexts["lesson_prompt"] = "Schedule this song?";
    CHECK(module.GetScreenIntent(state, schedule)->customActionName == "lesson.schedule");
    // The dialog for an already scheduled song would remove it: keep it.
    schedule.scenarioTexts["lesson_prompt"] = "Remove this song from your schedule?";
    CHECK(module.GetScreenIntent(state, schedule)->customActionName == "lesson.cancel");

    CareerObservation announcement;
    announcement.screenId = "grand_concert_schedule_notification";
    CHECK(module.GetScreenIntent(state, announcement)->customActionName == "schedule_notification.to_lessons");

    // Mid-scheduling there is no song to learn: never drop the scheduled one.
    CareerObservation dropScheduled;
    dropScheduled.screenId = "grand_concert_lesson_drop_scheduled";
    CHECK(module.GetScreenIntent(state, dropScheduled)->customActionName == "lesson_drop_scheduled.cancel");

    CareerObservation notice;
    notice.screenId = "grand_concert_lesson_notice";
    CHECK(module.GetScreenIntent(state, notice)->customActionName == "lesson_notice.close");

    // Back in the shop the song shows its "Scheduled" tag: leave.
    shop.scenarioFlags["lesson_card_3_scheduled"] = true;
    CHECK(module.GetScreenIntent(state, shop)->customActionName == "lessons.back");
}

TEST_CASE("Grand Concert module confirms learning a song over the scheduled one", "[GrandConcert][Lessons]")
{
    GrandConcertScenarioModule module;
    CareerState state;
    module.OnRunStart(state);
    CareerObservation shop;
    shop.screenId = "grand_concert_lessons";
    // Live run: Dream Sky is scheduled but short; The World's at Our Whim is the same tier and learnable.
    shop.scenarioTexts = {
        {"lesson_card_1_title", "Dream Sky"}, {"lesson_card_1_type", "Song"},
        {"lesson_card_2_title", "Ring Ring Diary"}, {"lesson_card_2_type", "Song"},
        {"lesson_card_3_title", "The World's at Our Whim"}, {"lesson_card_3_type", "Song"},
    };
    shop.scenarioFlags = {{"lesson_card_1_learnable", false}, {"lesson_card_2_learnable", false}, {"lesson_card_3_learnable", true},
        {"lesson_card_1_scheduled", true}};
    module.OnObserve(state, shop);
    REQUIRE(module.GetScreenIntent(state, shop)->customActionName == "lessons.card_3");

    CareerObservation dropScheduled;
    dropScheduled.screenId = "grand_concert_lesson_drop_scheduled";
    CHECK(module.GetScreenIntent(state, dropScheduled)->customActionName == "lesson_drop_scheduled.ok");
}

TEST_CASE("Grand Concert module taken over mid-lesson returns to the shop instead of looping", "[GrandConcert][Lessons]")
{
    // Live run: restarted on the drop-scheduled warning, it cancelled the warning and then
    // tapped Learn again on the confirmation behind it, forever.
    GrandConcertScenarioModule module;
    CareerState state;
    module.OnRunStart(state);
    CareerObservation dropScheduled;
    dropScheduled.screenId = "grand_concert_lesson_drop_scheduled";
    CHECK(module.GetScreenIntent(state, dropScheduled)->customActionName == "lesson_drop_scheduled.cancel");
    CareerObservation confirmation;
    confirmation.screenId = "grand_concert_lesson_confirmation";
    confirmation.scenarioTexts["lesson_title"] = "The World's at Our Whim";
    CHECK(module.GetScreenIntent(state, confirmation)->customActionName == "lesson.cancel");

    // Back in the shop it decides again, and then confirms both dialogs.
    CareerObservation shop;
    shop.screenId = "grand_concert_lessons";
    shop.scenarioTexts = {
        {"lesson_card_1_title", "Dream Sky"}, {"lesson_card_1_type", "Song"},
        {"lesson_card_2_title", "Ring Ring Diary"}, {"lesson_card_2_type", "Song"},
        {"lesson_card_3_title", "The World's at Our Whim"}, {"lesson_card_3_type", "Song"},
    };
    shop.scenarioFlags = {{"lesson_card_1_learnable", false}, {"lesson_card_2_learnable", false}, {"lesson_card_3_learnable", true},
        {"lesson_card_1_scheduled", true}};
    module.OnObserve(state, shop);
    REQUIRE(module.GetScreenIntent(state, shop)->customActionName == "lessons.card_3");
    CHECK(module.GetScreenIntent(state, confirmation)->customActionName == "lesson.learn");
    CHECK(module.GetScreenIntent(state, dropScheduled)->customActionName == "lesson_drop_scheduled.ok");
}

TEST_CASE("Grand Concert lessons spend everything before a concert", "[GrandConcert][Lessons]")
{
    using namespace UmaAssistant::CareerDomain::GrandConcert;
    LessonShop shop;
    // The best song is scheduled but short; a Low song and a technique are learnable.
    shop.cards = {
        {1, "Believe in Miracles!", true, "", std::nullopt, false, true},
        {2, "Ring Ring Diary", true, "", std::nullopt, true, false},
        {3, "Speed Training Basics", false, "Speed +6", std::nullopt, true, false},
    };
    LessonContext normal;
    normal.songsThisWindow = 4; // only High songs wanted: keep saving
    CHECK_FALSE(DecideLesson(shop, normal).slot.has_value());

    LessonContext beforeConcert = normal;
    beforeConcert.spendAll = true;
    auto decision = DecideLesson(shop, beforeConcert);
    CHECK(decision.slot == std::optional<int>{2}); // any affordable song first
    CHECK_FALSE(decision.schedule);

    shop.cards[1].learnable = false;
    CHECK(DecideLesson(shop, beforeConcert).slot == std::optional<int>{3}); // then techniques

    shop.cards[2].learnable = false;
    CHECK_FALSE(DecideLesson(shop, beforeConcert).slot.has_value()); // nothing left: leave
}

TEST_CASE("Grand Concert module spends everything from the Concert day until the concert", "[GrandConcert][Lessons]")
{
    GrandConcertScenarioModule module;
    CareerState state;
    module.OnRunStart(state);
    CareerObservation day;
    day.screenId = "grand_concert_concert_day";
    day.scenarioFlags["lessons_badge"] = true;
    module.OnObserve(state, day);
    REQUIRE(module.GetScreenIntent(state, day)->customActionName == "concert.lessons");

    CareerObservation shop;
    shop.screenId = "grand_concert_lessons";
    shop.scenarioTexts = {
        {"lesson_card_1_title", "Believe in Miracles!"}, {"lesson_card_1_type", "Song"},
        {"lesson_card_2_title", "Speed Training Basics"}, {"lesson_card_2_type", "Technique"},
        {"lesson_card_2_effect", "Speed +6"},
        {"lesson_card_3_title", "Ring Ring Diary"}, {"lesson_card_3_type", "Song"},
    };
    shop.scenarioFlags = {{"lesson_card_1_learnable", false}, {"lesson_card_2_learnable", true}, {"lesson_card_3_learnable", false},
        {"lesson_card_1_scheduled", true}};
    module.OnObserve(state, shop);
    // Outside a concert day this shop would be left to save for the scheduled song.
    CHECK(module.GetScreenIntent(state, shop)->customActionName == "lessons.card_2");
    // Many rounds are allowed: each learn deals new cards.
    for (int round = 0; round < 20; ++round)
        CHECK(module.GetScreenIntent(state, shop)->customActionName == "lessons.card_2");

    // After the concert, Career Main visits save points again.
    CareerObservation result;
    result.screenId = "grand_concert_concert_result";
    module.OnObserve(state, result);
    module.OnObserve(state, shop);
    CHECK(module.GetScreenIntent(state, shop)->customActionName == "lessons.back");
}
