#include "CareerEntryDetail.hpp"

#include "Career/SupportDeckComposition.hpp"
#include "Common/Text.hpp"

#include <algorithm>
#include <array>
#include <set>

namespace UmaAssistant::GameTasks::EntryDetail
{
namespace
{

using Options = TaskEngine::TaskGraphRunOptions;

const std::vector<double> kCardFaceScales{1.65, 1.70, 1.725, 1.75, 1.775, 1.80, 1.85, 1.90, 1.95};
const std::vector<double> kCardFaceFastScales{1.775};
constexpr std::array<int, 4> kGuestSlotRoi{630, 770, 160, 160};
constexpr int kOwnSlots = 5;
constexpr int kGuestSlot = 5;

// "ssr"/"sr"/"r" from catalog rarity "3"/"2"/"1"; empty when unknown.
std::string RarityKey(GameData::UmaSupportCardRecord const& card)
{
    auto const rarity = Text::ToLower(card.rarity);
    return rarity == "3" ? "ssr" : rarity == "2" ? "sr" : rarity == "1" ? "r" : "";
}

bool IsDeckType(std::string const& type)
{
    return type == "speed" || type == "stamina" || type == "power" || type == "guts" || type == "wit"
        || type == "friend";
}

std::string SlotName(int slot) { return std::to_string(slot + 1); }

std::vector<std::string> FilterActions(std::string const& rarity, std::string const& type)
{
    return {"support.ranked.display_settings", "support.ranked.filter_tab", "support.ranked.filter_reset",
        "support.ranked.filter_" + rarity, "support.ranked.filter_" + type, "support.ranked.filter_apply"};
}

// Highest-star selection keeps SR and SSR cards of one type, sorted by level.
std::vector<std::string> HighestStarActions(std::string const& type, char const* sortLevel)
{
    return {"support.ranked.display_settings", "support.ranked.filter_tab", "support.ranked.filter_reset",
        "support.ranked.filter_sr", "support.ranked.filter_ssr", "support.ranked.filter_" + type,
        "support.ranked.filter_apply", "support.ranked.display_settings", sortLevel,
        "support.ranked.sort_apply", "support.ranked.sort_desc"};
}

struct SlotEval
{
    bool empty{false};
    int cardId{0};
    double score{0.0};
    bool uncertain{false};
};
using Slots = std::array<SlotEval, 6>;

int OwnEmptyCount(Slots const& slots)
{
    return static_cast<int>(std::count_if(slots.begin(), slots.begin() + kOwnSlots,
        [](auto const& slot) { return slot.empty; }));
}

bool OwnSlotsContain(Slots const& slots, int cardId)
{
    return std::any_of(slots.begin(), slots.begin() + kOwnSlots,
        [&](auto const& slot) { return !slot.empty && slot.cardId == cardId; });
}

// First retained card that is no longer in an owned slot, or 0.
int FirstLostCard(Slots const& slots, std::set<int> const& retained)
{
    for (int id : retained)
        if (!OwnSlotsContain(slots, id)) return id;
    return 0;
}

enum class Modification { None, OwnedReplaced, FriendRemoved, OwnedFilled, FriendFilled };

struct Snapshot
{
    int ownEmptyCount{0};
    bool friendEmpty{false};
    bool friendMatched{false};
    std::set<int> claimedOwn;
};

class SupportDeckSetup
{
public:
    SupportDeckSetup(Career::CareerRuntimeConfig const& config, GameData::CareerSelectionCatalog const& catalogs,
        Career::CareerVisualResources& resources, TaskEngine::ITaskExecutionContext& context,
        CareerEntryResult& result)
        : m_config(config), m_catalogs(catalogs), m_resources(resources), m_context(context), m_result(result)
    {
    }

    bool Run()
    {
        if (m_config.supportDeckMode == "auto") return RunAction("support.auto_fill");
        if (m_config.supportDeckMode == "selected") return RunSelected();
        if (m_config.supportDeckMode == "highest-star") return RunHighestStar();
        return Fail("Unknown supportDeckMode: " + m_config.supportDeckMode);
    }

private:
    bool RunAction(std::string const& semantic, Options const& options = {})
    {
        return EntryDetail::RunAction(m_result, m_resources, m_context, "support_select", semantic, options);
    }

    bool RunActions(std::vector<std::string> const& semantics)
    {
        return std::all_of(semantics.begin(), semantics.end(), [&](auto const& semantic) { return RunAction(semantic); });
    }

    bool Fail(std::string message)
    {
        m_result.error = std::move(message);
        return false;
    }

    bool Cancelled()
    {
        if (!m_context.IsCancelled()) return false;
        m_result.cancelled = true;
        return true;
    }

    // Taps the center of a reference-space region without a fresh capture.
    bool TapCenter(TaskEngine::TaskRoi const& roi)
    {
        m_context.SetCoordinateReference(kReferenceWidth, kReferenceHeight);
        TaskEngine::TaskMatchResult frame;
        frame.referenceWidth = kReferenceWidth;
        frame.referenceHeight = kReferenceHeight;
        return m_context.TapMatch(roi.x + roi.width / 2, roi.y + roi.height / 2, frame);
    }

    bool TapRemoveText(TaskEngine::TaskRoi const& roi)
    {
        auto const detections = m_context.RecognizeText("en-US", roi);
        auto const remove = std::find_if(detections.begin(), detections.end(), [](auto const& text) {
            return Text::ToLower(text.text).find("remove") != std::string::npos;
        });
        return remove != detections.end() && TapOcrDetection(m_context, *remove);
    }

    bool MatchesScreenMarker(char const* screenId)
    {
        auto const* screen = m_resources.FindScreen(screenId);
        if (!screen || screen->templates.empty()) return false;
        auto const& marker = screen->templates.front();
        return m_context.MatchTemplateAdvanced(marker.path, marker.threshold, marker.roi, marker.algorithm,
            kReferenceWidth, kReferenceHeight, {}).found;
    }

    bool IsSupportFormationScreen()
    {
        if (MatchesScreenMarker("support_select") || MatchesScreenMarker("support_ready")) return true;
        for (auto const& detection : m_context.RecognizeText("en-US", TaskEngine::TaskRoi{50, 200, 800, 200}))
        {
            auto const text = Text::ToLower(detection.text);
            if (text.find("supportformation") != std::string::npos || text.find("formation") != std::string::npos)
                return true;
        }
        return false;
    }

    bool ApplyFilters(GameData::UmaSupportCardRecord const& card)
    {
        auto rarity = RarityKey(card);
        return RunActions(FilterActions(rarity.empty() ? "r" : rarity, Text::ToLower(card.type)));
    }

    bool SelectExactCard(std::filesystem::path const& path, bool friendPage)
    {
        Options exact;
        for (auto const* task : {"support_select_support_card_exact", "support_select_support_card_exact_fallback"})
        {
            exact.templateOverrides[task] = Paths::ToUtf8(path);
            if (friendPage)
            {
                exact.roiOverrides[task] = {25, 270, 190, 1060};
                exact.scaleCandidatesOverrides[task] = {0.85};
            }
        }
        return RunAction("support.ranked.select_exact_card", exact);
    }

    // ---- selected: converge the formation onto exact card IDs ----

    bool RunSelected()
    {
        auto const& ownIds = m_config.supportCardIds;
        m_friendId = m_config.friendSupportCardId;
        if (ownIds.size() != 5 && !(ownIds.size() == 6 && !m_friendId))
            return Fail("Selected support deck requires exactly five owned card IDs and one optional guest card.");
        m_targetOwnIds.assign(ownIds.begin(), ownIds.begin() + kOwnSlots);
        if (ownIds.size() == 6) m_friendId = ownIds.back();

        if (!m_visual.Load(m_config))
            return Fail("Failed to load career visual catalog for support deck configuration.");
        m_openAsset = m_visual.Asset("career.entry.support.open");
        if (m_openAsset.empty() || !std::filesystem::exists(m_openAsset))
            return Fail("Visual asset for support.open is missing: " + Paths::ToUtf8(m_openAsset));
        for (int i = 1; i <= 6; ++i)
        {
            if (!m_visual.Roi("career.entry.support.slot." + std::to_string(i)))
                return Fail("Visual catalog is missing support slot region: career.entry.support.slot." + std::to_string(i));
            if (!m_visual.Roi("career.entry.support.card_face." + std::to_string(i)))
                return Fail("Visual catalog is missing card face region: career.entry.support.card_face." + std::to_string(i));
        }
        if (!m_visual.Roi("career.entry.support.friend_remove"))
            return Fail("Visual catalog is missing region: career.entry.support.friend_remove");

        for (int id : m_targetOwnIds)
            if (!ValidateCard(id, false)) return false;
        if (m_friendId && !ValidateCard(*m_friendId, true)) return false;
        return ConvergeSelectedDeck();
    }

    bool ValidateCard(int id, bool isFriend)
    {
        auto const* card = m_catalogs.TryGetSupportCard(id);
        auto const path = m_catalogs.GetSupportCardTemplatePath(id);
        if (!card || !card->available || path.empty() || !std::filesystem::exists(path))
            return Fail(std::string(isFriend ? "Friend support card " : "Support card ")
                + std::to_string(id) + " is unavailable or has no valid identity template.");
        if (RarityKey(*card).empty() || !IsDeckType(Text::ToLower(card->type)))
            return Fail("Support card has unrecognized rarity/type metadata: " + std::to_string(id));
        return true;
    }

    TaskEngine::TaskRoi SlotRoi(int slot) const { return *m_visual.Roi("career.entry.support.slot." + SlotName(slot)); }
    TaskEngine::TaskRoi CardFaceRoi(int slot) const
    {
        return *m_visual.Roi("career.entry.support.card_face." + SlotName(slot));
    }

    // Returns false when any slot is borderline between empty and a card.
    bool ScanSlotsOnce(Slots& slots)
    {
        auto const threshold = m_visual.Threshold("career.entry.support.open", 0.82);
        m_context.SetCoordinateReference(kReferenceWidth, kReferenceHeight);
        bool anyUncertain = false;
        for (int slot = 0; slot < 6; ++slot)
        {
            static const std::vector<double> kOpenScales{1.0};
            auto const open = m_context.MatchTemplateAdvanced(Paths::ToUtf8(m_openAsset), 0.65, SlotRoi(slot),
                "MatchTemplateScaledFast", kReferenceWidth, kReferenceHeight, kOpenScales);
            if (open.found && open.score >= threshold)
            {
                slots[slot] = SlotEval{true, 0, open.score, false};
                continue;
            }

            auto const candidates = slot < kOwnSlots ? m_targetOwnIds
                : m_friendId ? std::vector<int>{*m_friendId} : std::vector<int>{};
            int bestId = 0;
            double bestScore = 0.0;
            double secondScore = 0.0;
            auto const faceRoi = CardFaceRoi(slot);
            auto matchCandidates = [&](bool fast) {
                bestId = 0;
                bestScore = secondScore = 0.0;
                for (int id : candidates)
                {
                    if (m_context.IsCancelled()) return;
                    auto const path = m_catalogs.GetSupportCardTemplatePath(id);
                    if (path.empty()) continue;
                    auto const match = m_context.MatchTemplateAdvanced(Paths::ToUtf8(path), 0.0, faceRoi,
                        fast ? "MatchTemplateScaledFast" : "MatchTemplate", kReferenceWidth, kReferenceHeight,
                        fast ? kCardFaceFastScales : kCardFaceScales);
                    if (!match.found) continue;
                    if (match.score > bestScore)
                    {
                        secondScore = bestScore;
                        bestScore = match.score;
                        bestId = id;
                    }
                    else if (match.score > secondScore)
                        secondScore = match.score;
                }
            };
            auto const confident = [&] { return bestScore >= 0.80 && bestScore - secondScore >= 0.08; };
            matchCandidates(true);
            // Most formations use the same card scale. Refine only an
            // uncertain identity, retaining the same acceptance threshold.
            if (!candidates.empty() && !confident()) matchCandidates(false);

            if (bestId > 0 && confident())
                slots[slot] = SlotEval{false, bestId, bestScore, false};
            else
            {
                bool const borderline = (open.found && open.score >= 0.65) || (bestId > 0 && bestScore >= 0.70);
                anyUncertain = anyUncertain || borderline;
                slots[slot] = SlotEval{false, 0, bestScore, borderline};
            }
        }
        return !anyUncertain;
    }

    bool ScanSlots(Slots& slots)
    {
        if (ScanSlotsOnce(slots)) return true;
        m_context.Sleep(200);
        if (!m_context.CaptureScreen() || !IsSupportFormationScreen()) return false;
        if (ScanSlotsOnce(slots)) return true;
        auto const uncertain = std::find_if(slots.begin(), slots.end(), [](auto const& slot) { return slot.uncertain; });
        if (uncertain != slots.end())
            m_result.error = "Support slot " + SlotName(static_cast<int>(uncertain - slots.begin()))
                + " could not be identified reliably after a second capture.";
        return false;
    }

    bool RemoveGuestCard()
    {
        if (Cancelled()) return false;
        auto const slot = SlotName(kGuestSlot);
        if (!TapCenter(SlotRoi(kGuestSlot))) return Fail("Could not tap occupied support slot " + slot + ".");
        m_context.Sleep(350);
        if (Cancelled()) return false;
        if (!m_context.CaptureScreen())
            return Fail("Failed to capture screen after tapping occupied support slot " + slot + ".");
        auto const removeRoi = m_visual.Roi("career.entry.support.friend_remove");
        if (!removeRoi) return Fail("Visual catalog is missing region: career.entry.support.friend_remove");
        if (!TapRemoveText(*removeRoi))
            return Fail("Could not verify the Remove action for occupied support slot " + slot + ".");
        m_context.Sleep(350);
        for (int retry = 0; retry < 5; ++retry)
        {
            if (Cancelled()) return false;
            if (m_context.CaptureScreen() && IsSupportFormationScreen()) return true;
            m_context.Sleep(200);
        }
        return Fail("UI did not return to Support Formation after removing card at slot " + slot + ".");
    }

    bool SelectCardForSlot(int id, int slot, bool friendPage, bool occupied = false)
    {
        auto const* card = m_catalogs.TryGetSupportCard(id);
        auto const path = m_catalogs.GetSupportCardTemplatePath(id);
        if (!card || !card->available || path.empty() || !std::filesystem::exists(path))
            return Fail("Support card " + std::to_string(id) + " is unavailable or has no identity template.");

        auto const slotRoi = SlotRoi(slot);
        // Owned slots open the card list directly, even when occupied.
        // The Remove menu belongs to the borrowed slot only.
        if (occupied && !friendPage)
        {
            if (Cancelled()) return false;
            if (!TapCenter(slotRoi)) return Fail("Could not open occupied support slot " + SlotName(slot) + ".");
            bool listReady = false;
            for (int retry = 0; retry < 5 && !listReady; ++retry)
            {
                m_context.Sleep(250);
                if (Cancelled()) return false;
                listReady = m_context.CaptureScreen()
                    && m_resources.MatchAsset("career.entry.support.display_settings", m_context).found;
            }
            if (!listReady)
                return Fail("Could not verify the card list for occupied support slot " + SlotName(slot) + ".");
        }
        else
        {
            Options open;
            open.searchRoiOverrides["support_select_support_open"] = {{slotRoi.x, slotRoi.y, slotRoi.width, slotRoi.height}};
            if (!RunAction("support.open", open))
                return Fail("Could not open support card selection for slot " + SlotName(slot) + ".");
        }
        if (!ApplyFilters(*card)) return false;
        if (!SelectExactCard(path, friendPage))
            return Fail("Could not select support card " + std::to_string(id) + " for slot " + SlotName(slot) + ".");
        return true;
    }

    bool VerifyModification(Slots const& slots) const
    {
        auto const& guest = slots[kGuestSlot];
        bool const retained = FirstLostCard(slots, m_before.claimedOwn) == 0;
        switch (m_lastModification)
        {
        case Modification::FriendRemoved:
            return guest.empty && OwnEmptyCount(slots) == m_before.ownEmptyCount && retained;
        case Modification::OwnedFilled:
        case Modification::OwnedReplaced:
        {
            int const expectedEmpty = m_before.ownEmptyCount - (m_lastModification == Modification::OwnedFilled ? 1 : 0);
            bool const guestKept = m_friendId && m_before.friendMatched
                ? !guest.empty && guest.cardId == *m_friendId
                : guest.empty == m_before.friendEmpty;
            return OwnEmptyCount(slots) == expectedEmpty && OwnSlotsContain(slots, m_lastCardId) && retained && guestKept;
        }
        case Modification::FriendFilled:
            return !guest.empty && guest.cardId == m_lastCardId && OwnEmptyCount(slots) == m_before.ownEmptyCount
                && retained;
        case Modification::None:
            break;
        }
        return false;
    }

    bool FailModification(Slots const& slots)
    {
        auto const& guest = slots[kGuestSlot];
        auto const slot = SlotName(m_lastSlot);
        switch (m_lastModification)
        {
        case Modification::FriendRemoved:
            return Fail(!guest.empty ? "Friend support slot 6 was not removed after Remove action."
                                     : "Owned support cards were unexpectedly modified during removal of friend slot 6.");
        case Modification::OwnedFilled:
        case Modification::OwnedReplaced:
            if (auto const lost = FirstLostCard(slots, m_before.claimedOwn))
                return Fail("Retained support card " + std::to_string(lost)
                    + " was overwritten or lost after selecting slot " + slot + ".");
            if (m_friendId && m_before.friendMatched && (guest.empty || guest.cardId != *m_friendId))
                return Fail("Friend support slot 6 was unexpectedly modified during selection of slot " + slot + ".");
            return Fail("Support card " + std::to_string(m_lastCardId) + " was not placed into slot " + slot + ".");
        case Modification::FriendFilled:
            return Fail(guest.empty || guest.cardId != m_lastCardId
                    ? "Friend support card " + std::to_string(m_lastCardId) + " was not placed into slot 6."
                    : std::string("Owned support cards were unexpectedly modified during fill of friend slot 6."));
        case Modification::None:
            break;
        }
        return false;
    }

    bool ConvergeSelectedDeck()
    {
        constexpr int kMaxModifications = 16;
        int modifications = 0;
        bool countsLogged = false;
        int retainedCount = 0;
        int replacedCount = 0;
        int filledCount = 0;

        for (int cycle = 0; cycle < 32; ++cycle)
        {
            if (Cancelled()) return false;
            if (!m_context.CaptureScreen()) return Fail("Failed to capture screen for support deck inspection.");
            if (!IsSupportFormationScreen()) return Fail("Current screen is not verified as Support Formation.");

            Slots slots;
            if (!ScanSlots(slots))
            {
                if (m_result.error.empty()) m_result.error = "Support deck slot recognition was interrupted or unverified.";
                return false;
            }

            if (m_lastModification != Modification::None)
            {
                if (!VerifyModification(slots))
                {
                    m_context.Sleep(300);
                    if (!m_context.CaptureScreen() || !IsSupportFormationScreen() || !ScanSlots(slots))
                        return Fail("Support deck slot recognition was interrupted after modification.");
                }
                if (!VerifyModification(slots)) return FailModification(slots);
                m_lastModification = Modification::None;
            }

            // Diff the scanned formation against the requested deck.
            std::set<int> remaining(m_targetOwnIds.begin(), m_targetOwnIds.end());
            std::set<int> claimedOwn;
            std::vector<int> unwantedOwnSlots;
            std::vector<int> emptyOwnSlots;
            for (int i = 0; i < kOwnSlots; ++i)
            {
                if (slots[i].empty)
                    emptyOwnSlots.push_back(i);
                else if (slots[i].cardId > 0 && remaining.erase(slots[i].cardId) > 0)
                    claimedOwn.insert(slots[i].cardId);
                else
                    unwantedOwnSlots.push_back(i);
            }
            std::vector<int> missingOwn;
            std::copy_if(m_targetOwnIds.begin(), m_targetOwnIds.end(), std::back_inserter(missingOwn),
                [&](int id) { return remaining.contains(id); });

            auto const& guest = slots[kGuestSlot];
            bool const friendNeedsFill = m_friendId && guest.empty;
            bool const friendNeedsRemove = m_friendId && !guest.empty && guest.cardId != *m_friendId;
            bool const friendMatched = !friendNeedsFill && !friendNeedsRemove;

            if (!countsLogged)
            {
                retainedCount = kOwnSlots - static_cast<int>(missingOwn.size()) + (m_friendId && friendMatched ? 1 : 0);
                replacedCount = static_cast<int>(unwantedOwnSlots.size()) + (friendNeedsRemove ? 1 : 0);
                filledCount = static_cast<int>(emptyOwnSlots.size()) + (friendNeedsFill ? 1 : 0);
                countsLogged = true;
            }

            if (missingOwn.empty() && unwantedOwnSlots.empty() && emptyOwnSlots.empty() && friendMatched)
            {
                m_context.Log("INFO", "Support configuration: " + std::to_string(retainedCount) + " retained, "
                    + std::to_string(replacedCount) + " replaced, " + std::to_string(filledCount) + " filled.");
                auto const startScreen = MatchesScreenMarker("support_ready") ? "support_ready" : "support_select";
                return EntryDetail::RunAction(m_result, m_resources, m_context, startScreen, "support.start");
            }
            if (modifications >= kMaxModifications)
                return Fail("Support deck configuration exceeded maximum modification steps.");

            m_before = Snapshot{static_cast<int>(emptyOwnSlots.size()), guest.empty, friendMatched, claimedOwn};
            auto const modify = [&](Modification kind, int slot, int cardId, auto&& action) {
                m_lastModification = kind;
                m_lastSlot = slot;
                m_lastCardId = cardId;
                if (!action()) return false;
                ++modifications;
                return true;
            };
            bool modified = false;
            if (friendNeedsRemove)
                modified = modify(Modification::FriendRemoved, kGuestSlot, guest.cardId, [&] { return RemoveGuestCard(); });
            else if (!missingOwn.empty() && !unwantedOwnSlots.empty())
                modified = modify(Modification::OwnedReplaced, unwantedOwnSlots.front(), missingOwn.front(),
                    [&] { return SelectCardForSlot(missingOwn.front(), unwantedOwnSlots.front(), false, true); });
            else if (!missingOwn.empty() && !emptyOwnSlots.empty())
                modified = modify(Modification::OwnedFilled, emptyOwnSlots.front(), missingOwn.front(),
                    [&] { return SelectCardForSlot(missingOwn.front(), emptyOwnSlots.front(), false); });
            else if (friendNeedsFill)
                modified = modify(Modification::FriendFilled, kGuestSlot, *m_friendId,
                    [&] { return SelectCardForSlot(*m_friendId, kGuestSlot, true); });
            else
                return Fail("Support deck configuration could not resolve slot differences.");
            if (!modified) return false;
        }
        return Fail("Support deck configuration exceeded maximum modification steps.");
    }

    // ---- highest-star: fill each slot with the best card of a type ----

    bool OpenGuestSlot()
    {
        Options open;
        open.searchRoiOverrides["support_select_support_open"] = {{kGuestSlotRoi[0], kGuestSlotRoi[1], kGuestSlotRoi[2], kGuestSlotRoi[3]}};
        if (RunAction("support.open", open)) return true;
        if (!m_context.CaptureScreen()) return false;
        if (!TapRemoveText(TaskEngine::TaskRoi{20, 140, 860, 130}))
            return Fail("Could not verify the Remove action for an occupied guest support slot.");
        m_result.error.clear();
        return RunAction("support.open", open);
    }

    bool RunHighestStar()
    {
        auto const friendId = m_config.friendSupportCardId;
        auto composition = Career::ParseSupportDeckTypes(m_config.supportDeckPreset);
        if (!composition || !Career::IsSixCardSupportDeck(*composition))
            return Fail("Support deck type counts must total six cards: " + m_config.supportDeckPreset);
        auto required = *composition;
        std::erase_if(required, [](auto const& entry) { return entry.second == 0; });
        // The original fixed preset reserved a separate friend slot.
        bool const legacyFriendSlot = m_config.supportDeckPreset == "speed2-stamina1-power1-wit1-friend1";
        std::string guestType;
        if (friendId)
        {
            auto const* friendCard = m_catalogs.TryGetSupportCard(*friendId);
            if (!friendCard || !friendCard->available) return Fail("Configured friend support card is unavailable.");
            guestType = Text::ToLower(friendCard->type);
            if (legacyFriendSlot)
                required.erase("friend");
            else
            {
                auto const type = required.find(guestType);
                if (type == required.end())
                    return Fail("Configured guest support card does not fit the selected highest-star preset.");
                if (--type->second == 0) required.erase(type);
            }
        }
        else if (legacyFriendSlot && required.erase("friend") > 0)
        {
            auto const& cards = m_catalogs.SupportCards();
            auto const candidate = std::find_if(cards.begin(), cards.end(), [](auto const& card) {
                auto const type = Text::ToLower(card.type);
                return card.available && IsDeckType(type) && type != "friend";
            });
            if (candidate == cards.end()) return Fail("Friend-slot preset has no usable support-card type in the catalog.");
            guestType = Text::ToLower(candidate->type);
        }
        else
        {
            // All presets describe six cards including the borrowed card. Reserve
            // its type before filling the five owned slots, even without a guest ID.
            guestType = required.contains("speed") ? "speed" : required.begin()->first;
            if (--required[guestType] == 0) required.erase(guestType);
        }

        if (!RunAction("support.reset_if_needed")) return false;
        static const std::array<std::array<int, 4>, 5> kOwnSlotRois{{
            {{90, 420, 160, 160}}, {{360, 420, 160, 160}}, {{630, 420, 160, 160}},
            {{90, 770, 160, 160}}, {{360, 770, 160, 160}}}};
        std::size_t slot = 0;
        for (auto const& [type, count] : required)
        {
            for (int index = 0; index < count; ++index)
            {
                if (slot >= kOwnSlotRois.size()) return Fail("Support preset exceeds available owned card slots.");
                auto const& roi = kOwnSlotRois[slot++];
                Options open;
                open.searchRoiOverrides["support_select_support_open"] = {{roi[0], roi[1], roi[2], roi[3]}};
                if (!RunAction("support.open", open) || !RunActions(HighestStarActions(type, "support.ranked.sort_level")))
                    return false;
                auto const* typeTemplate = m_resources.FindAsset("career.entry.support.type." + type);
                if (!typeTemplate) return Fail("Support preset type template is missing: " + type);
                // Keep already selected cards in front and select the next card of
                // the requested type through the catalog's stable horizontal ROI.
                Options best;
                for (auto const* task : {"support_select_support_top_card_ssr", "support_select_support_top_card_sr"})
                {
                    best.templateOverrides[task] = typeTemplate->path;
                    best.roiOverrides[task] = {35 + index * 166, 130, 165, 220};
                }
                if (!RunAction("support.ranked.select_highest_card", best)) return false;
            }
        }

        if (friendId)
        {
            auto const* card = m_catalogs.TryGetSupportCard(*friendId);
            auto const path = m_catalogs.GetSupportCardTemplatePath(*friendId);
            if (!card || !card->available || path.empty()) return Fail("Configured friend support card is unavailable.");
            if (!OpenGuestSlot() || !ApplyFilters(*card) || !SelectExactCard(path, true)) return false;
        }
        else
        {
            if (!OpenGuestSlot() || !RunActions(HighestStarActions(guestType, "support.ranked.friend_sort_level")))
                return false;
            auto const* typeTemplate = m_resources.FindAsset("career.entry.support.type.friend." + guestType);
            if (!typeTemplate) return Fail("Friend support template is missing for type " + guestType);
            Options best;
            best.templateOverrides["support_select_support_friend_top_card_ssr"] = typeTemplate->path;
            best.templateOverrides["support_select_support_friend_top_card_sr"] = typeTemplate->path;
            if (!RunAction("support.ranked.select_friend_highest_card", best)) return false;
        }
        return RunAction("support.start");
    }

    Career::CareerRuntimeConfig const& m_config;
    GameData::CareerSelectionCatalog const& m_catalogs;
    Career::CareerVisualResources& m_resources;
    TaskEngine::ITaskExecutionContext& m_context;
    CareerEntryResult& m_result;

    VisualCatalog m_visual;
    std::filesystem::path m_openAsset;
    std::vector<int> m_targetOwnIds;
    std::optional<int> m_friendId;
    Modification m_lastModification{Modification::None};
    int m_lastSlot{-1};
    int m_lastCardId{0};
    Snapshot m_before;
};

} // namespace

bool ConfigureSupportDeck(Career::CareerRuntimeConfig const& config,
    GameData::CareerSelectionCatalog const& catalogs,
    Career::CareerVisualResources& resources, TaskEngine::ITaskExecutionContext& context,
    CareerEntryResult& result)
{
    return SupportDeckSetup(config, catalogs, resources, context, result).Run();
}

} // namespace UmaAssistant::GameTasks::EntryDetail
