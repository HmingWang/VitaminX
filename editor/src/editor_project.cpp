module vx.editor.app;
import std;
import vx.core;
import vx.io;

namespace vx::editor_app {
namespace {
using Json = vx::io::JsonValue;

std::string field(const Json& data, std::string_view name) {
    const auto* value = data.find(name);
    return value ? std::string(value->as_string().value_or("")) : "";
}

std::string new_id() {
    std::random_device random;
    std::string id(32, '0');
    for (auto& ch : id) ch = "0123456789abcdef"[random() % 16];
    id[12] = '4';
    id[16] = "89ab"[random() % 4];
    return id;
}
}

void VitaminXEditorApp::process_imports() {
    if (converter_.valid()) {
        if (converter_.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) return;
        import_status_ = converter_.get() ? "角色已导入，打开项目 / Content 查看" : "转换失败，请检查 Blender 路径和模型";
        refresh_asset_entries();
        return;
    }
    const auto path = import_queue_.front();
    import_queue_.erase(import_queue_.begin());
    if (options_.project.empty()) {
        options_.project = "projects/Local";
        if (auto st = open_project(); !st) {
            import_status_ = st.error().format();
            options_.project.clear();
            return;
        }
    }
    auto entry = register_model(path);
    if (!entry) { import_status_ = entry.error().format(); return; }
    thumbnails_.erase(entry->guid);
    converter_ = std::async(std::launch::async,convert_character,options_,*entry);
    import_status_ = std::format("转换中 {}，待处理 {} 项",entry->source,import_queue_.size());
    refresh_asset_entries();
}

vx::Status VitaminXEditorApp::open_project() {
    const auto root = std::filesystem::absolute(options_.project);
    std::error_code ec;
    for (auto dir : {"SourceAssets", "Content", "Cache", "Saved", "Builds"}) {
        std::filesystem::create_directories(root / dir, ec);
        if (ec) return vx::err(vx::ErrorCode::InvalidArgument, "项目目录不可用");
    }
    if (auto st = vfs().mount("/project", std::make_shared<vx::io::PhysicalMount>(root, false)); !st) return st;
    constexpr auto manifest = "/project/game.vxproject";
    if (!vfs().exists(manifest)) {
        if (auto st = vfs().write_text(manifest, R"({"format":"VitaminX/1","scene":"Content/main.json"})"); !st) return st;
    }
    auto source = vfs().read_text(manifest);
    if (!source) return std::unexpected(source.error());
    auto project = vx::io::parse_json(*source);
    if (!project || field(*project, "format") != "VitaminX/1")
        return vx::err(vx::ErrorCode::InvalidArgument, "不支持的项目版本");
    auto files = vfs().list_dir("/project/Content");
    if (!files) return std::unexpected(files.error());
    for (const auto& file : *files) {
        if (!file.ends_with(".meta")) continue;
        auto text = vfs().read_text("/project/Content/" + file);
        if (!text) return std::unexpected(text.error());
        auto json = vx::io::parse_json(*text);
        if (!json) return std::unexpected(json.error());
        ProjectAsset record{field(*json,"guid"), field(*json,"source"), {}};
        if (record.guid.size()!=32 || record.guid+".meta" != file || record.source.empty() ||
            std::ranges::any_of(catalog_, [&](const auto& a){return a.source == record.source;}))
            return vx::err(vx::ErrorCode::InvalidArgument, "资产元数据无效或重复");
        if (auto* list = json->find("dependencies"); list && list->as_array())
            for (const auto& item : *list->as_array()) record.dependencies.emplace_back(item.as_string().value_or(""));
        catalog_.push_back(std::move(record));
    }
    vx::log::info("已打开游戏项目，登记资产 {} 个", catalog_.size());
    return vx::ok();
}

vx::Result<ProjectAsset> VitaminXEditorApp::register_model(std::string source) {
    if (!source.starts_with("/workspace/") && !source.starts_with("/project/")) source = "/workspace/" + source;
    if (source.contains("..") || source.contains('\\') || !vfs().exists(source) || !to_lower_copy(source).ends_with(".fbx"))
        return vx::err(vx::ErrorCode::InvalidArgument, "请选择工作区或项目内的 FBX 文件");
    auto it = std::ranges::find(catalog_, source, &ProjectAsset::source);
    ProjectAsset entry{it == catalog_.end() ? new_id() : it->guid, source, {}};
    const auto dir = source.substr(0,source.rfind('/')) + "/Textures";
    Json deps = Json::array();
    if (auto files = vfs().list_dir(dir)) {
        std::ranges::sort(*files);
        for (const auto& file : *files) if (to_lower_copy(file).ends_with(".dds")) {
            entry.dependencies.push_back(dir + "/" + file);
            deps.push(entry.dependencies.back());
        }
    }
    Json data = Json::object();
    data.set("guid",entry.guid);
    data.set("source",source);
    data.set("dependencies",std::move(deps));
    if (auto st = vfs().write_text("/project/Content/"+entry.guid+".meta",vx::io::dump_json(data,2)); !st)
        return std::unexpected(st.error());
    if (it == catalog_.end()) catalog_.push_back(entry);
    else *it = entry;
    vx::log::info("角色资产 {}，依赖 {} 张贴图",entry.guid,entry.dependencies.size());
    return entry;
}
}
