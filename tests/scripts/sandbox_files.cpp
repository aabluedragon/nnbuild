// The engine-independent portion of the script sandbox. Pass an empty,
// absolute test directory. Also runs under Emscripten's virtual filesystem.
#include "nnbjs_sandbox.h"

#include <cassert>
#include <cstdio>
#include <fstream>
#include <sys/stat.h>
#ifdef _WIN32
# include <direct.h>
#else
# include <unistd.h>
#endif

using namespace nnbjs;

static void directory(std::string const &path)
{
#ifdef _WIN32
    assert(!_mkdir(path.c_str()));
#else
    assert(!mkdir(path.c_str(), 0700));
#endif
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    std::string const home = canonicalPath(argv[1]);
    assert(!home.empty());
    unsigned grants = 0;
    assert(!parsePermissions("", grants) && !parsePermissions("network,server", grants));
    assert(!parsePermissions("*", grants) && !parsePermissions("FS", grants));
    assert(!parsePermissions("fs,", grants) && !parsePermissions("network,,chat", grants));
    assert(parsePermissions("fs-read,console", grants) && grants == (Read | Console));
    directory(home + "/a");
    directory(home + "/b");
    directory(home + "/a/netcache");
    directory(home + "/a/sub");
    auto const a = home + "/a/index.js", b = home + "/b/index.js", remote = home + "/a/netcache/in.ts";
    std::ofstream(a) << "first";
    std::ofstream(b) << "second";
    std::ofstream(remote) << "remote";
    assert(entryPath(a) == a && entryPath(remote).empty());
    for (auto const &ext : {".ts", ".JS", ".CjS", ".MTS", ".CtS", ".mjs"})
        assert(isSource(std::string("mod") + ext));
    assert(!isSource("a.js.map") && !isSource("a.ts/name.zip"));
    assert(isReserved("C:\\foo\\NETCACHE\\foo.ts") && isReserved("foo/.nnbuild-mod-data/x.js"));
    assert(isAutomatic("AUTOJS\\mod/index.js") && !isAutomatic("xautojs/mod/index.js"));
    Sandbox first(home, a, false, 0), second(home, b, false, 0), again(home, a, false, 0);
    Sandbox project(home, home + "/a", true, ~0u), cached(home, remote, false, ~0u);
    assert(!project.grants && !cached.grants && !cached.write("x", "x", false));
    assert(first.storage() != second.storage() && again.storage() == first.storage());
    assert(!first.allows(Read) && !first.allows(Network) && !first.allows(Server));
    assert(first.resolve(a, "./index.js") == a);
    assert(first.resolve(home + "/a/sub/mod.ts", "../index.js") == a);
    assert(first.resolve(a, "../b/index.js").empty());
    assert(first.resolve(a, "netcache/in.ts").empty());
    assert(first.resolve(a, "file.txt").empty());
    std::string depth;
    for (int i = 0; i < 31; ++i) depth += "d/";
    assert(!first.resolve(a, depth + "leaf.ts").empty());
    assert(first.resolve(a, depth + "d/leaf.ts").empty());
    Sandbox overlapping(home, a, false, 0, {}, {home + "/a/sub/server.ts", home + "/a/operator.js"});
    assert(overlapping.resolve(a, "./sub/secret.js").empty());
    assert(overlapping.resolve(a, "./SUB/server.ts").empty());
    assert(overlapping.resolve(a, "sub/../operator.js").empty());
    assert(overlapping.resolve(a, "./subdir/ok.ts") == home + "/a/subdir/ok.ts");
    assert(overlapping.resolve(a, "./index.js") == a);
    Sandbox local(home, a, false, Network);
    assert(local.resolve(a, "autojs/other/helper.js").empty());
    std::string content;
    assert(first.source(a, content) && content == "first");
    assert(!first.source("", content));
    assert(!first.source(b, content) && !first.source(remote, content));
    assert(first.write("prefs", "my", false));
    assert(second.write("prefs", "other", false));
    assert(first.write("prefs", " mod", true));
    assert(again.read("./prefs", content) && content == "my mod");
    assert(second.read("prefs", content) && content == "other");
    assert(first.mkdir("test") && first.mkdir("test"));
    assert(first.rename("data:prefs", "test/saved"));
    Info st;
    assert(first.info("test", st) && st.directory);
    assert(first.info("test/saved", st) && !st.directory && st.size == 6);
    std::vector<std::string> files;
    assert(first.list(".", files) && files.size() == 1 && files[0] == "test");
    for (auto const &name : std::vector<std::string>{"../bad", "./../bad", "test\\..\\bad", "/bad",
              "C:/bad", "C:bad", "\\\\share\\file", "test:stream", "data:../bad", std::string("x\0y", 3), b})
    {
        assert(!first.read(name, content) && !first.info(name, st) && !first.list(name, files));
        assert(!first.write(name, "bad", false) && !first.write(name, "bad", true));
        assert(!first.rename(name, "bad") && !first.rename("test/saved", name));
        assert(!first.remove(name) && !first.mkdir(name));
    }
    assert(first.remove("test/saved"));
    Sandbox admin(home, a, false, grants | Server);
    assert(admin.read(b, content) && content == "second");
    assert(!admin.write(b, "bad", false) && !admin.remove(b));
    assert(!admin.source(remote, content) && admin.resolve(a, b).empty());
    assert(admin.write("data:prefs", "admin", false) && !first.read("prefs", content));
    Sandbox editor(home, a, false, Read | Write);
    assert(editor.write(home + "/external", "granted", false));
    assert(editor.read(home + "/external", content) && content == "granted");
    assert(editor.remove(home + "/external"));
    assert(!editor.rename("data:test", home + "/external"));
    assert(!editor.rename(home + "/external", "data:test"));
    // Archive storage cannot be used to designate a privileged entry.
    Sandbox zip(home, home + "/a", true, ~0u, home + "/file.zip");
    Sandbox againZip(home, home + "/b", true, ~0u, home + "/file.zip");
    Sandbox netZip(home, home + "/b", true, ~0u, home + "/netcache/file.zip");
    assert(zip.storage() == againZip.storage() && !zip.grants && zip.storage() != project.storage());
    assert(!netZip.grants && netZip.storage().empty() && netZip.root().empty());
    assert(!netZip.write("test", "bad", false));
    // Include nested files and directories when counting entries. Existing
    // files can still be updated or removed after hitting the limit.
    assert(project.mkdir("sub"));
    for (int i = 0; i < 1023; ++i)
        std::ofstream(project.storage() + "/sub/" + std::to_string(i)) << "x";
    assert(!project.mkdir("extra") && !project.write("extra", "x", false));
    assert(project.write("sub/0", "y", false));
    assert(project.remove("sub/1") && project.mkdir("extra"));
    directory(home + "/autojs");
    directory(home + "/autojs/foo");
    std::ofstream(home + "/autojs/foo/index.js") << "first";
    std::ofstream(home + "/autojs/foo/index.ts") << "preferred";
    assert(autoEntries(home) == std::vector<std::string>{home + "/autojs/foo/index.ts"});
#ifdef _WIN32
    for (auto const &name : {"con.txt", "aux .js", "NUL", "LPT1", "COM1.log", "LONGNA~1.TXT"})
        assert(!first.write(name, "bad", false));
#endif
#ifndef __EMSCRIPTEN__
    // Check quotas using actual files left behind by a prior run.
    {
        std::string const block(16 * 1024 * 1024, 'x');
        assert(zip.write("a", block, false) && !againZip.write("a", "!", true));
        assert(zip.write("b", block, false) && !againZip.write("c", "!", false));
        assert(againZip.write("b", "smaller", false));
        assert(againZip.write("c", "!", false));
        assert(zip.read("b", content) && content == "smaller");
        assert(zip.remove("a"));
    }
#endif
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
    assert(!symlink((home + "/b").c_str(), (home + "/autojs/alias").c_str()));
    assert(autoEntries(home).size() == 1);
    assert(first.write("keep", "origin", false));
    assert(!symlink(b.c_str(), (first.storage() + "/link").c_str()));
    assert(!symlink((home + "/b").c_str(), (first.storage() + "/dir").c_str()));
    assert(!link(b.c_str(), (first.storage() + "/hard").c_str()));
    assert(!symlink(remote.c_str(), (home + "/a/link.ts").c_str()));
    assert(entryPath(home + "/a/link.ts").empty());
    assert(!first.source(home + "/a/link.ts", content));
    for (auto const &name : {"link", "dir/index.js", "hard"})
    {
        assert(!first.read(name, content) && !first.write(name, "bad", false));
        assert(!first.info(name, st) && !first.remove(name));
        assert(!first.rename("keep", name));
    }
    assert(first.read("keep", content) && content == "origin");
    assert(!first.list("dir", files));
    assert(!first.mkdir("dir/nested"));
    assert(admin.read(b, content) && content == "second");
#endif
    puts("Script storage tests passed");
}
