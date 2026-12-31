module vx.editor.app;
import std;
import vx.core;
import vx.io;
import vx.ui;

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

void VitaminXEditorApp::draw_character_import(vx::ui::UiContext& ui) {
    const auto record = std::ranges::find_if(catalog_, [&](const auto& item){return item.path()==active_character_;});
    if (record==catalog_.end() || !ui.collapsing_header("角色导入与材质",false)) return;
    ui.label_wrapped(record->source);
    if (!import_status_.empty()) ui.label_wrapped(import_status_);
    if (converter_.valid() || !import_queue_.empty()) return;
    const auto path = "/project/Content/" + record->guid + ".import.json";
    if (settings_id_!=record->guid) {
        auto text = vfs().read_text(path);
        if (!text) { ui.label("未找到导入设置"); return; }
        auto json = vx::io::parse_json(*text);
        if (!json || !json->is_object()) { ui.label("导入设置解析失败"); return; }
        settings_ = std::move(*json);
        settings_id_ = record->guid;
    }
    const auto slider = [&](Json& obj,const char* key,const char* title,float init,float min) {
        auto* item = obj.find(key);
        float value = item ? static_cast<float>(item->as_f64().value_or(init)) : init;
        if (ui.slider_float(title,value,min,1)) obj.set(key,static_cast<double>(value));
    };
    slider(settings_,"lod_ratio","保留面数比例",1,0.05f);
    const auto* size = settings_.find("size");
    if (ui.begin_combo("贴图上限",std::to_string(size ? size->as_i64().value_or(512) : 512))) {
        for (int n : {256,512,1024,2048,4096})
            if (ui.selectable(std::to_string(n),false)) settings_.set("size",n);
        ui.end_combo();
    }
    if (auto* bones = settings_.find("bones"); bones && bones->as_object() && ui.collapsing_header("人形骨骼映射",false)) {
        for (auto& [name,id] : *bones->as_object()) {
            std::string target{id.as_string().value_or("")};
            if (ui.text_input(name,target)) id = Json{target};
        }
    }
    if (auto* mats = settings_.find("materials"); mats && mats->as_object()) {
        for (auto& [name,mat] : *mats->as_object()) {
            if (!ui.collapsing_header(name,false)) continue;
            ui.push_id(name);
            const auto select = [&](const char* key,const char* title) {
                const auto current = field(mat,key);
                if (ui.begin_combo(title,current.empty() ? "无" : current)) {
                    if (ui.selectable("无",current.empty())) mat.set(key,"");
                    for (const auto& file : record->dependencies) {
                        const auto label = file.substr(file.rfind('/')+1);
                        if (ui.selectable(label,label==current)) mat.set(key,label);
                    }
                    ui.end_combo();
                }
            };
            select("color","基础色");
            select("normal","法线");
            slider(mat,"metallic","金属度",0,0);
            slider(mat,"roughness","粗糙度",0.65f,0.04f);
            ui.pop_id();
        }
    }
    if (ui.button("保存设置并重新导入")) {
        if (auto st = vfs().write_text(path,vx::io::dump_json(settings_,2)); !st)
            import_status_ = st.error().format();
        else import_queue_.push_back(record->source);
    }
    ui.same_line();
    if (ui.button("放弃修改")) settings_id_.clear();
    ui.label_wrapped("导入完成后重新打开项目或新建训练场应用。新建前请保存场景。");
}

void VitaminXEditorApp::process_imports() {
    if (converter_.valid()) {
        if (converter_.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) return;
        const bool converted = converter_.get();
        settings_id_.clear();
        if (converted) {
            asset_dir_ = "/project/Content";
            thumbnails_.clear();
        }
        import_status_ = converted ? "角色已导入，打开项目 / Content 查看" : "转换失败，请检查 Blender 路径和模型";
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
    active_character_ = entry->path();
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
