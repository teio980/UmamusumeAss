#include "GrandConcertScenarioModule.hpp"

#include "UmaAssistantCore/Common/Text.hpp"

#include <memory>

namespace UmaAssistant::CareerDomain
{
namespace
{

std::string ScenarioText(const CareerObservation& observation, const std::string& key)
{
    const auto found = observation.scenarioTexts.find(key);
    return found == observation.scenarioTexts.end() ? std::string{} : found->second;
}

bool Flag(const CareerObservation& observation, const std::string& key)
{
    const auto found = observation.scenarioFlags.find(key);
    return found != observation.scenarioFlags.end() && found->second;
}

bool ConsumesTurn(ActionIntentKind kind)
{
    return kind == ActionIntentKind::Training || kind == ActionIntentKind::Rest
        || kind == ActionIntentKind::Infirmary || kind == ActionIntentKind::Recreation
        || kind == ActionIntentKind::Race;
}

} // namespace

void GrandConcertScenarioModule::OnRunStart(CareerState& state, bool continueExistingCareer)
{
    UraScenarioModule::OnRunStart(state, continueExistingCareer);
    m_songsThisWindow = 0;
    m_beforeConcert = false;
    ResetVisit();
}

void GrandConcertScenarioModule::ResetVisit()
{
    m_visited = false;
    m_shopActions = 0;
    m_chosenTitle.clear();
    m_chosenSong = false;
    m_chosenSchedule = false;
    m_blockedTitles.clear();
}

void GrandConcertScenarioModule::OnObserve(CareerState& state, const CareerObservation& observation)
{
    UraScenarioModule::OnObserve(state, observation);
    const auto id = Text::ToLower(observation.screenId);
    if (id == "grand_concert_lessons")
        m_visited = true;
    else if (id == "grand_concert_concert_day" || id == "complete_career_entry")
        m_beforeConcert = true; // the points are worth nothing after this
    else if (id == "grand_concert_concert_result")
    {
        m_songsThisWindow = 0; // songs now count toward the next concert
        m_beforeConcert = false;
        ResetVisit();
    }
}

void GrandConcertScenarioModule::OnTurnActionSubmitted(
    CareerState& state,
    const ActionIntent& intent,
    const CareerObservation& source)
{
    UraScenarioModule::OnTurnActionSubmitted(state, intent, source);
    if (intent.scenarioAction)
    {
        if (intent.customActionName == "lesson.learn" && m_chosenSong)
            ++m_songsThisWindow;
        return;
    }
    if (ConsumesTurn(intent.kind))
        ResetVisit();
}

std::optional<ActionIntent> GrandConcertScenarioModule::GetScreenIntent(
    const CareerState& state,
    const CareerObservation& observation) const
{
    const auto id = Text::ToLower(observation.screenId);
    if (id == "career_main")
    {
        // Before turn 5 the button is a "?" and the shop is locked. Without the "!"
        // badge nothing is learnable; with an "N more" tag the scheduled song is
        // still short, and the points are being saved for it.
        if (m_visited || Text::ToLower(ScenarioText(observation, "lessons_button")).find("lesson") == std::string::npos
            || !Flag(observation, "lessons_badge") || Flag(observation, "points_short"))
            return std::nullopt;
        return ActionIntent::MakeScenarioAction("action.lessons", "A lesson is learnable; check the Lessons shop.");
    }
    // The career is over: spend the remaining points before Complete Career.
    if (id == "complete_career_entry")
    {
        if (!m_visited && Flag(observation, "lessons_badge"))
            return ActionIntent::MakeScenarioAction("complete.lessons", "Spend the remaining Performance Points.");
        return std::nullopt;
    }
    if (id == "grand_concert_concert_day")
    {
        if (!m_visited && Flag(observation, "lessons_badge"))
            return ActionIntent::MakeScenarioAction("concert.lessons", "A lesson is learnable before the concert.");
        return ActionIntent::MakeScenarioAction("concert.open", "Start the concert.");
    }
    // The Grand Concert's huddle before the stage.
    if (id == "grand_concert_on_stage")
        return ActionIntent::MakeScenarioAction("concert.on_stage", "Go on stage.");
    // The banner-less ending story after the Grand Concert plays by itself.
    if (id == "grand_concert_story_event")
        return ActionIntent::MakeScenarioAction("event.advance", "Let the Grand Concert story play.");
    // The final Grand Concert asks whether to skip its cutscene: tick the box, then Start.
    if (id == "grand_concert_concert_confirmation")
        return Flag(observation, "skip_cutscene_unchecked")
            ? ActionIntent::MakeScenarioAction("concert.skip_cutscene_start", "Skip the Grand Concert cutscene and start.")
            : ActionIntent::MakeScenarioAction("concert.start", "Start the concert.");
    if (id == "grand_concert_lessons")
    {
        if (++m_shopActions > (m_beforeConcert ? kMaxShopActionsBeforeConcert : kMaxShopActionsPerVisit))
            return ActionIntent::MakeScenarioAction("lessons.back", "Leave the Lessons shop after too many decisions.");
        GrandConcert::LessonContext context;
        if (state.energy.IsReliable()) context.energy = state.energy.Value();
        context.songsThisWindow = m_songsThisWindow;
        context.blockedTitles = m_blockedTitles;
        context.spendAll = m_beforeConcert;
        const auto shop = GrandConcert::ReadLessonShop(observation.scenarioTexts);
        const auto decision = GrandConcert::DecideLesson(shop, context);
        if (!decision.slot)
            return ActionIntent::MakeScenarioAction("lessons.back", decision.reason);
        for (const auto& card : shop.cards)
            if (card.slot == *decision.slot)
            {
                m_chosenTitle = card.title;
                m_chosenSong = card.song;
                m_chosenSchedule = decision.schedule;
            }
        return ActionIntent::MakeScenarioAction("lessons.card_" + std::to_string(*decision.slot), decision.reason);
    }
    if (id == "grand_concert_lesson_confirmation")
    {
        const auto title = GrandConcert::NormalizeTitle(ScenarioText(observation, "lesson_title"));
        const auto chosen = GrandConcert::NormalizeTitle(m_chosenTitle);
        // Taken over mid-flow (or the warning was declined): nothing was chosen
        // this visit, so go back to the shop and decide there.
        if (chosen.empty())
            return ActionIntent::MakeScenarioAction("lesson.cancel", "No lesson was chosen; decide in the shop.");
        if (!title.empty() && title.find(chosen) == std::string::npos
            && chosen.find(title) == std::string::npos)
            return ActionIntent::MakeScenarioAction("lesson.cancel", "The confirmation shows a different lesson than chosen.");
        return ActionIntent::MakeScenarioAction("lesson.learn", "Learn " + m_chosenTitle + ".");
    }
    // "Your trainee won't be able to learn the scheduled song": the policy only
    // learns another song over a scheduled one when it is close enough, so confirm.
    if (id == "grand_concert_lesson_drop_scheduled")
    {
        if (!m_chosenTitle.empty() && !m_chosenSchedule)
            return ActionIntent::MakeScenarioAction("lesson_drop_scheduled.ok",
                "Learn " + m_chosenTitle + " instead of the scheduled song.");
        if (!m_chosenTitle.empty()) m_blockedTitles.push_back(m_chosenTitle);
        m_chosenTitle.clear(); // the confirmation behind this dialog is cancelled next
        return ActionIntent::MakeScenarioAction("lesson_drop_scheduled.cancel", "Keep the scheduled song.");
    }
    if (id == "grand_concert_lesson_schedule")
    {
        const bool removing = Text::ToLower(ScenarioText(observation, "lesson_prompt")).find("remove") != std::string::npos;
        if (m_chosenSchedule && !removing)
            return ActionIntent::MakeScenarioAction("lesson.schedule", "Schedule " + m_chosenTitle + ".");
        // A misread card: unaffordable when it looked affordable, or already
        // scheduled. Keep the existing schedule and skip the card this visit.
        if (!m_chosenTitle.empty()) m_blockedTitles.push_back(m_chosenTitle);
        return ActionIntent::MakeScenarioAction("lesson.cancel", removing
            ? "Keep the song scheduled." : "Do not schedule; the lesson is not affordable.");
    }
    // "The song you scheduled can now be learned": go learn it.
    if (id == "grand_concert_schedule_notification")
        return ActionIntent::MakeScenarioAction("schedule_notification.to_lessons", "The scheduled song can now be learned.");
    if (id == "grand_concert_lesson_notice")
        return ActionIntent::MakeScenarioAction("lesson_notice.close", "Close the scheduling notice.");
    return UraScenarioModule::GetScreenIntent(state, observation);
}

void GrandConcertScenarioModule::Register()
{
    ScenarioRegistry::Instance().RegisterFactory("grand_concert", [] {
        return std::make_shared<GrandConcertScenarioModule>();
    });
}

} // namespace UmaAssistant::CareerDomain
