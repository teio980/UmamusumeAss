#include "CareerCatalog.hpp"

#include "Common/PathEncoding.hpp"
#include "Common/Text.hpp"

#include <fstream>
#include <set>

namespace UmaAssistant::Career
{

std::filesystem::path ResolveInsideRoot(const std::filesystem::path& allowedRoot,
    const std::filesystem::path& baseDirectory, const std::string& relativePath)
{
    auto path = Paths::FromUtf8(relativePath);
    if (path.is_relative())
        path = baseDirectory / path;
    const auto root = std::filesystem::absolute(allowedRoot).lexically_normal();
    const auto absolute = std::filesystem::absolute(path.lexically_normal()).lexically_normal();
    const auto relative = absolute.lexically_relative(root);
    if (relative.empty() || *relative.begin() == "..")
        return {};
    return absolute;
}

std::optional<TaskEngine::TaskRoi> ParseRoi(const nlohmann::json& value)
{
    if (!value.is_array() || value.size() < 4)
        return std::nullopt;
    try
    {
        return TaskEngine::TaskRoi{value[0].get<int>(), value[1].get<int>(), value[2].get<int>(), value[3].get<int>()};
    }
    catch (...)
    {
        return std::nullopt;
    }
}

namespace
{

std::optional<CareerVisualAssetDefinition> ParseAsset(const std::string& id, const nlohmann::json& value,
    const std::filesystem::path& catalogDirectory, const std::filesystem::path& allowedRoot,
    std::vector<std::string>& diagnostics)
{
    if (!value.is_object() || !value.contains("path") || !value["path"].is_string())
        return std::nullopt;
    CareerVisualAssetDefinition asset;
    asset.semanticId = id;
    const auto resolved = ResolveInsideRoot(allowedRoot, catalogDirectory, value["path"].get<std::string>());
    if (resolved.empty())
    {
        diagnostics.push_back(id + ": catalog asset escapes fixed career resource root");
        return std::nullopt;
    }
    asset.path = Paths::ToUtf8(resolved);
    asset.threshold = value.value("threshold", 0.86);
    if (value.contains("roi"))
        asset.roi = ParseRoi(value["roi"]);
    if (!std::filesystem::is_regular_file(resolved))
    {
        diagnostics.push_back(id + ": missing catalog asset: " + asset.path);
        return std::nullopt;
    }
    return asset;
}

} // namespace

bool CareerCatalog::Load(const nlohmann::json& document, const std::filesystem::path& catalogDirectory,
    const std::filesystem::path& allowedRoot, std::vector<std::string>& diagnostics)
{
    m_directory = catalogDirectory;
    m_assets.clear();
    m_regions.clear();
    m_collections.clear();
    if (!document.is_object() || document.value("schemaVersion", 0) != 1
        || !document.contains("assets") || !document["assets"].is_object())
        return false;

    for (const auto& [id, value] : document["assets"].items())
        if (auto asset = ParseAsset(id, value, catalogDirectory, allowedRoot, diagnostics))
            m_assets.emplace(Text::ToLower(id), std::move(*asset));
    if (document.contains("collections") && document["collections"].is_object())
        for (const auto& [id, value] : document["collections"].items())
            if (value.is_object()) m_collections.emplace(Text::ToLower(id), value);
    if (document.contains("regions") && document["regions"].is_object())
        for (const auto& [id, value] : document["regions"].items())
            m_regions.emplace(Text::ToLower(id), value);
    return true;
}

bool CareerCatalog::LoadOverlay(const nlohmann::json& document, const std::filesystem::path& catalogDirectory,
    const std::filesystem::path& allowedRoot, std::vector<std::string>& diagnostics)
{
    if (!document.is_object() || document.value("schemaVersion", 0) != 1)
        return false;
    std::set<std::string> overrides;
    if (const auto list = document.find("overrides"); list != document.end())
    {
        if (!list->is_array())
        {
            diagnostics.push_back("Catalog patch overrides must be an array of ids.");
            return false;
        }
        for (const auto& id : *list)
            if (id.is_string()) overrides.insert(Text::ToLower(id.get<std::string>()));
    }
    std::set<std::string> used;
    // A patch may add ids freely; replacing a base id must be declared in overrides.
    auto admit = [&](const std::string& id, bool exists, const char* kind) {
        const auto key = Text::ToLower(id);
        const bool declared = overrides.contains(key);
        if (exists && !declared)
        {
            diagnostics.push_back(std::string("Catalog patch redefines base ") + kind + " '" + id
                + "' without listing it in overrides.");
            return false;
        }
        if (!exists && declared)
        {
            diagnostics.push_back(std::string("Catalog patch overrides ") + kind + " '" + id
                + "', which the base catalog does not define.");
            return false;
        }
        used.insert(key);
        return true;
    };

    if (const auto assets = document.find("assets"); assets != document.end() && assets->is_object())
        for (const auto& [id, value] : assets->items())
        {
            if (!admit(id, m_assets.contains(Text::ToLower(id)), "asset")) return false;
            auto asset = ParseAsset(id, value, catalogDirectory, allowedRoot, diagnostics);
            if (!asset) return false;
            m_assets.insert_or_assign(Text::ToLower(id), std::move(*asset));
        }
    if (const auto regions = document.find("regions"); regions != document.end() && regions->is_object())
        for (const auto& [id, value] : regions->items())
        {
            if (!admit(id, m_regions.contains(Text::ToLower(id)), "region")) return false;
            m_regions.insert_or_assign(Text::ToLower(id), value);
        }
    if (const auto collections = document.find("collections"); collections != document.end()
        && collections->is_object())
        for (const auto& [id, value] : collections->items())
        {
            if (!value.is_object()) continue;
            if (!admit(id, m_collections.contains(Text::ToLower(id)), "collection")) return false;
            auto collection = value;
            // Collection roots resolve against the base catalog directory, so
            // a patch's own root is made absolute here.
            if (collection.contains("root") && collection["root"].is_string())
            {
                const auto root = ResolveInsideRoot(allowedRoot, catalogDirectory, collection["root"].get<std::string>());
                if (root.empty())
                {
                    diagnostics.push_back(id + ": catalog patch collection root escapes the resource root");
                    return false;
                }
                collection["root"] = Paths::ToUtf8(root);
            }
            m_collections.insert_or_assign(Text::ToLower(id), std::move(collection));
        }
    for (const auto& id : overrides)
        if (!used.contains(id))
        {
            diagnostics.push_back("Catalog patch lists '" + id + "' in overrides but does not define it.");
            return false;
        }
    return true;
}

bool CareerCatalog::LoadDefault(const std::filesystem::path& resourceDirectory)
{
    const auto directory = resourceDirectory / "hachimi" / "career";
    std::ifstream input(directory / "catalog.json", std::ios::binary);
    if (!input) return false;
    nlohmann::json document;
    try { input >> document; }
    catch (...) { return false; }
    std::vector<std::string> ignored;
    return document.is_object() && document.contains("regions") && document["regions"].is_object()
        && Load(document, directory, resourceDirectory, ignored);
}

const CareerVisualAssetDefinition* CareerCatalog::FindAsset(const std::string& id) const noexcept
{
    const auto it = m_assets.find(Text::ToLower(id));
    return it == m_assets.end() ? nullptr : &it->second;
}

const nlohmann::json* CareerCatalog::FindRegion(const std::string& id) const noexcept
{
    const auto it = m_regions.find(Text::ToLower(id));
    return it == m_regions.end() ? nullptr : &it->second;
}

const nlohmann::json* CareerCatalog::FindCollection(const std::string& id) const noexcept
{
    const auto it = m_collections.find(Text::ToLower(id));
    return it == m_collections.end() ? nullptr : &it->second;
}

std::optional<TaskEngine::TaskRoi> CareerCatalog::RegionRoi(const std::string& id, bool focused) const
{
    const auto* region = FindRegion(id);
    if (!region || !region->is_object()) return std::nullopt;
    const auto direct = region->find(focused ? "focusedRoi" : "roi");
    if (direct != region->end()) return ParseRoi(*direct);
    if (focused && region->contains("metadata") && (*region)["metadata"].is_object())
    {
        const auto& metadata = (*region)["metadata"];
        if (const auto badge = metadata.find("badgeRoi"); badge != metadata.end()) return ParseRoi(*badge);
    }
    return std::nullopt;
}

std::vector<int> CareerCatalog::RegionInts(const std::string& id, const std::string& key) const
{
    const auto* region = FindRegion(id);
    if (!region || !region->is_object() || !region->contains(key) || !(*region)[key].is_array()) return {};
    std::vector<int> result;
    for (const auto& item : (*region)[key])
    {
        if (!item.is_number_integer()) return {};
        result.push_back(item.get<int>());
    }
    return result;
}

} // namespace UmaAssistant::Career
