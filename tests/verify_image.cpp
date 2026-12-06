// macOS/portable test: walk every volume of an APFS image, SHA-256 every regular file,
// compare against a manifest ("<sha256>  <VOLNAME>/<path>" lines, as produced by scripts/make-testimages.sh).
#include "../core/apfs.hpp"
#include "../core/sha256.hpp"
#include <cstdio>
#include <fstream>
#include <map>
#include <string>

using namespace apfsbridge;
static int failures = 0, checked = 0;
static std::map<std::string, std::string> expected;

static void walk(const Entry &dir, const std::string &prefix) {
    for (const Entry &c : dir.children()) {
        std::string n = c.name(), path = prefix + "/" + n;
        if (c.isDirectory()) { walk(c, path); continue; }
        if (!c.isRegular()) continue;
        auto it = expected.find(path);
        if (it == expected.end()) continue;            // e.g. system files not in manifest
        Sha256 h; std::vector<char> buf(1 << 20); uint64_t off = 0, sz = c.size();
        while (off < sz) { size_t r = c.read(off, buf.data(), buf.size()); if (!r) break; h.update(buf.data(), r); off += r; }
        std::string got = h.finalHex();
        bool ok = (off == sz && got == it->second);
        printf("%s  %s  (%llu bytes)\n", ok ? "PASS" : "FAIL", path.c_str(), (unsigned long long)sz);
        if (!ok) failures++;
        checked++; expected.erase(it);
    }
}

int main(int argc, char **argv) {
    if (argc != 3) { fprintf(stderr, "usage: verify_image <image> <manifest>\n"); return 2; }
    std::ifstream m(argv[2]); std::string line;
    while (std::getline(m, line)) if (line.size() > 66) expected[line.substr(66)] = line.substr(0, 64);
    size_t total = expected.size();
    try {
        Container c = Container::openFile(argv[1]);
        printf("libfsapfs %s, container %llu bytes, %d volumes\n", libraryVersion(), (unsigned long long)c.size(), c.volumeCount());
        for (int i = 0; i < c.volumeCount(); i++) {
            Volume v = c.volume(i);
            printf("volume %d: %s%s\n", i, v.name().c_str(), v.isLocked() ? " [ENCRYPTED]" : "");
            if (v.isLocked()) continue;
            walk(v.root(), v.name());
        }
    } catch (const std::exception &e) { fprintf(stderr, "ERROR: %s\n", e.what()); return 1; }
    for (auto &kv : expected) { printf("MISSING  %s\n", kv.first.c_str()); failures++; }
    printf("\n%d/%zu files verified, %d failures\n", checked, total, failures);
    return failures ? 1 : 0;
}
