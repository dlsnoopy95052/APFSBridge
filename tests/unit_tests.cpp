// Portable unit tests (run on macOS). Image-based tests are skipped if no image path is given.
#include "../core/apfs_meta.hpp"
#include "../core/gpt.hpp"
#include "../core/probe.hpp"
#include "../core/rofs.hpp"
#include "../core/sha256.hpp"
#include "../core/textutil.hpp"
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace apfsbridge;
static int fails = 0, passes = 0;
#define EXPECT(cond) do { if (cond) passes++; else { fails++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } } while (0)

static std::string sha(const std::string &s) { Sha256 h; h.update(s.data(), s.size()); return h.finalHex(); }

static void testSha() {
    EXPECT(sha("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    EXPECT(sha("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    EXPECT(sha(std::string(1000000, 'a')) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}
static void testUtf() {
    std::string cjk = "\xE4\xB8\xAD\xE6\x96\x87\xE3\x83\x95\xE3\x82\xA1";          // 中文ファ
    std::u16string u = utf8ToUtf16(cjk);
    EXPECT(u.size() == 4 && u[0] == 0x4E2D);
    EXPECT(utf16ToUtf8(u.data(), u.size()) == cjk);
    std::string emoji = "\xF0\x9F\x98\x80";                                        // U+1F600
    u = utf8ToUtf16(emoji);
    EXPECT(u.size() == 2 && u[0] == 0xD83D && u[1] == 0xDE00);
    EXPECT(utf16ToUtf8(u.data(), u.size()) == emoji);
    char16_t lone[] = { 0xD800 };
    EXPECT(utf16ToUtf8(lone, 1) == "\xEF\xBF\xBD");
    EXPECT(utf8ToUtf16("\xFF").size() == 1);
}
static void testPathTime() {
    EXPECT(normalizePath("\\") == "/");
    EXPECT(normalizePath("") == "/");
    EXPECT(normalizePath("\\a\\b") == "/a/b");
    EXPECT(normalizePath("/a//b/") == "/a/b");
    EXPECT(posixNsToFiletime(0) == 116444736000000000ULL);
    EXPECT(posixNsToFiletime(INT64_MIN) > 0);                 // year 1677: still after 1601
    EXPECT(posixNsToFiletime(1700000000LL * 1000000000LL) == 116444736000000000ULL + 17000000000000000ULL);
}

static void testImage(const char *img) {
    Container c = Container::openFile(img);
    EXPECT(c.volumeCount() == 2);
    ReadOnlyFs fs(c.volume(0));
    EXPECT(fs.volumeName() == "VOL_ONE");
    auto root = fs.open("\\");
    EXPECT(root->info.isDirectory);
    int n = 0; bool sawCjk = false;
    fs.listDirectory(*root, [&](const std::string &name, const NodeInfo &) { n++; if (name == "\xE4\xB8\xAD\xE6\x96\x87\xE7\x9B\xAE\xE5\xBD\x95") sawCjk = true; return true; });
    EXPECT(n >= 6); EXPECT(sawCjk);
    auto h = fs.open("\\hello.txt");
    EXPECT(h->info.size == 10);
    char buf[32] = {0};
    EXPECT(fs.read(*h, 0, buf, sizeof buf) == 10 && !memcmp(buf, "hello apfs", 10));
    EXPECT(fs.read(*h, 6, buf, 4) == 4 && !memcmp(buf, "apfs", 4));
    EXPECT(fs.read(*h, 10, buf, 4) == 0);                  // at EOF
    EXPECT(fs.read(*h, 1u << 30, buf, 4) == 0);            // far past EOF
    EXPECT(h->info.write > 116444736000000000ULL);         // sane mtime (after 1970)
    auto d = fs.open("\\docs\\deep\\er\\est\\file.txt");
    EXPECT(d->info.size == 4);
    auto big = fs.open("\\big_4.5GB.bin");
    EXPECT(big->info.size > 4294967296ULL);
    EXPECT(fs.read(*big, 4294967296ULL + 100, buf, 16) == 16);   // read past 4 GiB boundary
    bool nf = false; try { fs.open("\\nope.txt"); } catch (const FsError &e) { nf = e.status == FsStatus::NotFound; }
    EXPECT(nf);
    bool isd = false; try { fs.read(*root, 0, buf, 1); } catch (const FsError &e) { isd = e.status == FsStatus::IsADirectory; }
    EXPECT(isd);
    bool nad = false; try { fs.listDirectory(*h, [](const std::string &, const NodeInfo &) { return true; }); } catch (const FsError &e) { nad = e.status == FsStatus::NotADirectory; }
    EXPECT(nad);
    // Case-insensitive volume (macOS default): different case resolves.
    EXPECT(fs.open("\\HELLO.TXT")->info.size == 10);
}

int main(int argc, char **argv) {
    testSha(); testUtf(); testPathTime();
    if (argc > 1) { try { testImage(argv[1]); } catch (const std::exception &e) { printf("FAIL exception: %s\n", e.what()); fails++; } }
    else printf("(image tests skipped)\n");
    printf("%d passed, %d failed\n", passes, fails);
    return fails ? 1 : 0;
}
