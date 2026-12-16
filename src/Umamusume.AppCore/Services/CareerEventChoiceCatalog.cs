using System.Globalization;
using System.Text;
using System.Text.Json;

namespace Umamusume.AppCore.Services;

/// <summary>One option of a training event, labelled for a settings list.</summary>
public sealed record CareerEventOption(int Number, string Label, string Effects, double Score, bool IsRecommended);

/// <summary>A training event with choices, from <c>resource/uma/database/global/events.json</c>.</summary>
public sealed record CareerEventInfo(
    string Key,
    string Name,
    string Source,
    string Owner,
    IReadOnlyList<int> TraineeIds,
    IReadOnlyList<int> SupportCardIds,
    string? ScenarioPackage,
    int RecommendedOption,
    string RecommendedReason,
    IReadOnlyList<CareerEventOption> Options);

/// <summary>
/// Training events whose option the Career task picks. Each event has a
/// recommended option (the database's <c>recommended_option</c>); a task stores
/// only the events the user changed, as <c>eventChoices</c>: event key to option number.
/// The native core reads the same file and the same setting.
/// </summary>
public static class CareerEventChoiceCatalog
{
    public const string DatabasePath = "resource/uma/database/global/events.json";
    public const string SettingKey = "eventChoices";

    /// <param name="resolvePath">Turns a resource-relative path into a full path.</param>
    /// <param name="english">Label effects in English instead of Chinese.</param>
    public static IReadOnlyList<CareerEventInfo> Load(Func<string, string> resolvePath, bool english)
    {
        ArgumentNullException.ThrowIfNull(resolvePath);
        try
        {
            using var events = JsonDocument.Parse(File.ReadAllText(resolvePath(DatabasePath)));
            var names = new Names(resolvePath, events.RootElement);
            var result = new List<CareerEventInfo>();
            foreach (var item in events.RootElement.GetProperty("events").EnumerateArray())
            {
                if (!Bool(item, "has_choices")) continue;
                var key = Text(item, "event_key");
                var choices = item.TryGetProperty("choices", out var c) && c.ValueKind == JsonValueKind.Array
                    ? c.EnumerateArray().ToList() : [];
                if (key.Length == 0 || choices.Count < 2) continue;
                var recommended = Int(item, "recommended_option") ?? 1;
                var options = choices.Select((choice, index) =>
                {
                    var effects = Describe(choice, names, english);
                    var number = index + 1;
                    var recommendedText = number == recommended ? (english ? " (Recommended)" : "（推荐）") : "";
                    var label = english ? $"Option {number}{recommendedText}: {effects}" : $"选项 {number}{recommendedText}：{effects}";
                    var score = choice.TryGetProperty("score", out var s) && s.ValueKind == JsonValueKind.Number ? s.GetDouble() : 0;
                    return new CareerEventOption(number, label, effects, score, number == recommended);
                }).ToList();
                var source = Text(item, "source");
                var trainees = Ints(item, "trainee_ids");
                var cards = Ints(item, "support_card_ids");
                var scenarioId = Int(item, "scenario_id");
                result.Add(new CareerEventInfo(key, Text(item, "name_en"), source,
                    names.Owner(source, trainees, cards, scenarioId, english), trainees, cards,
                    scenarioId is int id ? names.ScenarioPackage(id) : null,
                    recommended, Text(item, "recommended_reason"), options));
            }
            return result;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException
                                       or KeyNotFoundException or InvalidOperationException)
        {
            return [];
        }
    }

    /// <summary>True when the event can happen in a Career with this trainee, deck and scenario.</summary>
    /// <param name="supportCardIds">Empty when the deck is filled automatically: every card counts.</param>
    public static bool AppliesTo(CareerEventInfo item, int? traineeId, IReadOnlyCollection<int> supportCardIds,
        string? scenarioPackage) => item.Source switch
    {
        "trainee" => traineeId is int id && item.TraineeIds.Contains(id),
        "support_card" => supportCardIds.Count == 0 || item.SupportCardIds.Any(supportCardIds.Contains),
        "scenario" => string.Equals(item.ScenarioPackage, scenarioPackage ?? CareerScenarioCatalog.DefaultScenarioId,
            StringComparison.OrdinalIgnoreCase),
        _ => true,
    };

    private static string Describe(JsonElement choice, Names names, bool english)
    {
        if (!choice.TryGetProperty("effects", out var effects) || effects.ValueKind != JsonValueKind.Array)
            return english ? "No listed effects" : "无已知效果";
        var parts = new List<string>();
        var text = new StringBuilder();
        foreach (var effect in effects.EnumerateArray())
        {
            var type = Text(effect, "type");
            if (type is "line_break" or "condition" or "note") continue;
            if (type == "or")
            {
                if (parts.Count > 0) Flush();
                var chance = Text(effect, "chance");
                text.Append(english ? "or " : "或 ");
                if (chance.Length > 0) text.Append(chance.TrimStart('~')).Append("% ");
                continue;
            }
            parts.Add(EffectText(type, effect, names, english));
        }
        Flush();
        var result = text.ToString().Trim();
        if (result.StartsWith(english ? "or " : "或 ", StringComparison.Ordinal))
            result = english ? "Random: " + result : "随机：" + result;
        return result.Length == 0 ? (english ? "No listed effects" : "无已知效果") : result;

        void Flush()
        {
            if (parts.Count == 0) return;
            text.Append(string.Join(english ? ", " : "、", parts.Distinct())).Append(english ? "; " : "；");
            parts.Clear();
        }
    }

    private static string EffectText(string type, JsonElement effect, Names names, bool english)
    {
        var value = effect.TryGetProperty("value", out var v) ? v : default;
        var amount = value.ValueKind == JsonValueKind.Number
            ? value.GetInt32().ToString("+0;-0", CultureInfo.InvariantCulture)
            : value.ValueKind == JsonValueKind.String ? value.GetString() ?? "" : "";
        string With(string zh, string en) => ((english ? en : zh) + " " + amount).Trim();
        var skill = Int(effect, "skill_id") is int skillId ? names.Skill(skillId) : "?";
        var status = Int(effect, "status_id") is int statusId ? names.Status(statusId) : "";
        return type switch
        {
            "speed" => With("速度", "Speed"),
            "stamina" => With("耐力", "Stamina"),
            "power" => With("力量", "Power"),
            "guts" => With("根性", "Guts"),
            "wit" => With("智力", "Wit"),
            "energy" => With("体力", "Energy"),
            "max_energy" => With("体力上限", "Max energy"),
            "all_stats" => With("全属性", "All stats"),
            "random_stats" => With($"随机 {Int(effect, "count") ?? 1} 项属性", $"{Int(effect, "count") ?? 1} random stat(s)"),
            "stats" => With("属性", "Stats"),
            "highest_stat" => With("最高属性", "Highest stat"),
            "lowest_stat" => With("最低属性", "Lowest stat"),
            "last_trained_stat" => With("上次训练的属性", "Last trained stat"),
            "skill_points" => With("技能点", "Skill points"),
            "skill_hint" => english ? $"{skill} hint {amount}".Trim() : $"「{skill}」提示 {amount}".Trim(),
            "skill_hint_one_of" => english ? "One skill hint" : "技能提示（其一）",
            "obtain_skill" => english ? $"Learn {skill}" : $"获得技能「{skill}」",
            "lose_skill" => english ? $"Lose {skill}" : $"失去技能「{skill}」",
            "strategy_hint" => english ? "Strategy skill hint" : "跑法技能提示",
            "race_related_hint" => english ? "Race skill hint" : "比赛相关技能提示",
            "track_hint" => english ? "Track skill hint" : "赛场技能提示",
            "obtain_status" => english ? $"Get {status}" : $"获得状态「{status}」",
            "remove_status" => english ? $"Remove {status}" : $"移除状态「{status}」",
            "heal_status" => english ? "Heal a bad status" : "治愈负面状态",
            "heal_all_statuses" => english ? "Heal all bad statuses" : "治愈所有负面状态",
            "bond" or "bond_lowest" or "bond_random" or "bond_lowest_count" or "bond_chairman" => With("羁绊", "Bond"),
            "fans" => With("粉丝", "Fans"),
            "mood" => With("干劲", "Mood"),
            "full_energy" => english ? "Full energy" : "体力全满",
            "nothing" => english ? "Nothing happens" : "无事发生",
            "chain_ended" => english ? "Event chain ends" : "连续事件结束",
            "race_rewards" => english ? "Race rewards" : "比赛奖励",
            _ => With(type.Replace('_', ' '), type.Replace('_', ' ')),
        };
    }

    /// <summary>Names of the trainees, cards, skills and statuses the events refer to.</summary>
    private sealed class Names
    {
        private readonly Dictionary<int, string> _trainees = new();
        private readonly Dictionary<int, string> _cards = new();
        private readonly Dictionary<int, string> _skills = new();
        private readonly Dictionary<int, string> _statuses = new();
        private readonly Dictionary<int, (string Name, string? Package)> _scenarios = new();

        public Names(Func<string, string> resolvePath, JsonElement events)
        {
            Read(resolvePath, "resource/uma/database/global/trainees.json", root => root.EnumerateArray(),
                item => (Int(item, "trainee_id"), $"{Text(item, "title_en")} {Text(item, "name_en")}".Trim()), _trainees);
            Read(resolvePath, "resource/uma/database/global/support_cards.json", root => root.EnumerateArray(),
                item => (Int(item, "support_card_id"), Text(item, "name_en")), _cards);
            Read(resolvePath, "resource/uma/database/global/skills.json",
                root => root.GetProperty("skills").EnumerateArray(),
                item => (Int(item, "skillId"), Text(item, "skillName")), _skills);
            if (events.TryGetProperty("statuses", out var statuses) && statuses.ValueKind == JsonValueKind.Object)
                foreach (var status in statuses.EnumerateObject())
                    if (int.TryParse(status.Name, out var id)) _statuses[id] = Text(status.Value, "name_en");
            if (events.TryGetProperty("scenarios", out var scenarios) && scenarios.ValueKind == JsonValueKind.Array)
                foreach (var scenario in scenarios.EnumerateArray())
                    if (Int(scenario, "scenario_id") is int id)
                        _scenarios[id] = (Text(scenario, "name_en"), scenario.TryGetProperty("package", out var p)
                            && p.ValueKind == JsonValueKind.String ? p.GetString() : null);
        }

        public string Skill(int id) => _skills.GetValueOrDefault(id) ?? $"#{id}";
        public string Status(int id) => _statuses.GetValueOrDefault(id) ?? $"#{id}";
        public string? ScenarioPackage(int id) => _scenarios.TryGetValue(id, out var s) ? s.Package : null;

        public string Owner(string source, IReadOnlyList<int> trainees, IReadOnlyList<int> cards, int? scenarioId, bool english)
        {
            static string List(IEnumerable<string> names, bool english)
            {
                var all = names.Distinct().ToList();
                return all.Count <= 2 ? string.Join(english ? ", " : "、", all)
                    : string.Join(english ? ", " : "、", all.Take(2)) + (english ? $" +{all.Count - 2} more" : $" 等 {all.Count} 个");
            }
            return source switch
            {
                "trainee" => List(trainees.Select(id => _trainees.GetValueOrDefault(id) ?? $"#{id}"), english),
                "support_card" => List(cards.Select(id => _cards.GetValueOrDefault(id) ?? $"#{id}"), english),
                "scenario" => (english ? "Scenario: " : "剧本：")
                    + (scenarioId is int id && _scenarios.TryGetValue(id, out var s) ? s.Name : "?"),
                _ => english ? "Any trainee" : "通用事件",
            };
        }

        private static void Read(Func<string, string> resolvePath, string path,
            Func<JsonElement, IEnumerable<JsonElement>> rows, Func<JsonElement, (int?, string)> select,
            Dictionary<int, string> target)
        {
            try
            {
                using var document = JsonDocument.Parse(File.ReadAllText(resolvePath(path)));
                foreach (var row in rows(document.RootElement))
                    if (select(row) is (int id, var name) && name.Length > 0) target[id] = name;
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException
                                           or KeyNotFoundException or InvalidOperationException)
            {
                // Names are cosmetic; the list falls back to ids.
            }
        }
    }

    private static string Text(JsonElement item, string key) =>
        item.ValueKind == JsonValueKind.Object && item.TryGetProperty(key, out var value) && value.ValueKind == JsonValueKind.String
            ? value.GetString() ?? "" : "";

    private static bool Bool(JsonElement item, string key) =>
        item.TryGetProperty(key, out var value) && value.ValueKind == JsonValueKind.True;

    private static int? Int(JsonElement item, string key) =>
        item.ValueKind == JsonValueKind.Object && item.TryGetProperty(key, out var value)
        && value.ValueKind == JsonValueKind.Number && value.TryGetInt32(out var number) ? number : null;

    private static List<int> Ints(JsonElement item, string key) =>
        item.TryGetProperty(key, out var value) && value.ValueKind == JsonValueKind.Array
            ? value.EnumerateArray().Where(v => v.ValueKind == JsonValueKind.Number).Select(v => v.GetInt32()).ToList()
            : [];
}
