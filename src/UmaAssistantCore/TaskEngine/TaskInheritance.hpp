#pragma once

#include <string>
#include <unordered_set>

namespace UmaAssistant::TaskEngine
{

// Expands `"baseTask": "<name>"` in a pipeline document's `tasks` object.
// The derived task starts from a copy of the (recursively resolved) base task
// in the same document; its own fields replace the inherited ones wholesale.
// Returns false for a missing base, a non-object task, or an inheritance cycle.
template <typename JsonT>
bool ResolveTaskInheritance(JsonT& root)
{
    if (!root.is_object() || !root.contains("tasks"))
        return true;
    auto& tasks = root["tasks"];
    if (!tasks.is_object())
        return false;

    std::unordered_set<std::string> resolving;
    auto resolve = [&](auto& self, const std::string& name) -> bool {
        auto it = tasks.find(name);
        if (it == tasks.end() || !it->is_object())
            return false;
        auto base = it->find("baseTask");
        if (base == it->end())
            return true;
        if (!base->is_string() || !resolving.insert(name).second)
            return false;
        const auto baseName = base->template get<std::string>();
        if (!self(self, baseName))
            return false;
        JsonT merged = tasks[baseName];
        for (auto field = it->begin(); field != it->end(); ++field)
        {
            if (field.key() != "baseTask")
                merged[field.key()] = field.value();
        }
        resolving.erase(name);
        tasks[name] = std::move(merged);
        return true;
    };

    for (auto it = tasks.begin(); it != tasks.end(); ++it)
    {
        if (!resolve(resolve, it.key()))
            return false;
    }
    return true;
}

} // namespace UmaAssistant::TaskEngine
