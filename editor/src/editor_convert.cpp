module;
#if defined(_WIN32)
#include <process.h>
#else
#include <spawn.h>
#include <sys/wait.h>
#include <errno.h>
extern char** environ;
#endif
module vx.editor.app;
import std;
import vx.core;

namespace vx::editor_app {
namespace {
using Path = std::filesystem::path;

// 直接传递参数，不经命令解释器，支持路径中的空格。
bool run_converter(const std::vector<Path>& arguments) {
#if defined(_WIN32)
    std::vector<std::wstring> quoted;
    for (const auto& path : arguments) quoted.push_back(L"\"" + path.wstring() + L"\"");
    std::vector<const wchar_t*> argv;
    for (const auto& arg : quoted) argv.push_back(arg.c_str());
    argv.push_back(nullptr);
    return _wspawnvp(_P_WAIT,arguments.front().c_str(),argv.data()) == 0;
#else
    std::vector<char*> argv;
    for (const auto& path : arguments) argv.push_back(const_cast<char*>(path.c_str()));
    argv.push_back(nullptr);
    pid_t pid{};
    if (posix_spawnp(&pid,argv.front(),nullptr,nullptr,argv.data(),environ)) return false;
    int status{};
    while (waitpid(pid,&status,0) < 0) if (errno != EINTR) return false;
    return WIFEXITED(status) && WEXITSTATUS(status)==0;
#endif
}
}

bool convert_character(const EditorOptions& opts, const ProjectAsset& asset) {
    try {
        const Path project = std::filesystem::absolute(opts.project);
        const Path root{VX_PROJECT_ROOT};
        const Path input = asset.source.starts_with("/workspace/") ?
            root/asset.source.substr(11) : project/asset.source.substr(9);
        const Path cache = project/"Cache";
        const Path cooked = cache/(asset.guid+".glb");
        const Path target = project/"Content"/(asset.guid+".glb");
        const Path config = project/"Content"/(asset.guid+".import.json");
        const std::vector<Path> args{opts.blender, "-b", "--factory-startup", "--disable-autoexec",
            "--python-exit-code", "1", "-P", root/"editor/tools/import_character.py",
            "--",input,cooked,cache/(asset.guid+".rgb"),config};
        if (!run_converter(args) || !std::filesystem::is_regular_file(cooked)) return false;
        std::filesystem::rename(cooked,target);
        vx::log::info("角色转换完成，输出 {} 字节",std::filesystem::file_size(target));
        return true;
    } catch (const std::exception& ex) {
        vx::log::error("转换角色失败 {}",ex.what());
        return false;
    }
}
}
