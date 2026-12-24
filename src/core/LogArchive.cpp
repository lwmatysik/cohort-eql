#include "core/LogArchive.h"

#include <cstdio>
#include <filesystem>
#include <fstream>

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

#include "core/Paths.h"
#include "core/Tailer.h"

namespace eqb {
namespace fs = std::filesystem;

namespace {
std::FILE* openForWriting(const fs::path& p) {
#ifdef _WIN32
    return _wfopen(p.c_str(), L"wb");
#else
    return std::fopen(p.c_str(), "wb");
#endif
}
bool toDisk(std::FILE* f) {
    if (std::fflush(f) != 0) return false;
#ifdef _WIN32
    return _commit(_fileno(f)) == 0;
#else
    return fsync(fileno(f)) == 0;
#endif
}
}  // namespace

bool cutLog(const std::string& log, uint64_t cut, const std::function<bool(const std::string&)>& before, std::string& err) {
    const fs::path live = toPath(log);
    fs::path part = live;
    part += ".archiving";
    std::error_code ec;
    const auto fail = [&](const std::string& why) {
        err = why;
        std::error_code ignored;
        fs::remove(part, ignored);
        return false;
    };
    uint64_t copied = cut;
    {
        std::ifstream in(live, std::ios::binary);
        if (!in || fs::file_size(live, ec) < cut || ec) return fail("couldn't read the log");
        char last = '\n';
        if (cut > 0) in.seekg(static_cast<std::streamoff>(cut - 1)), in.get(last);
        if (!in || last != '\n') return fail("the log isn't what was archived");
        std::FILE* out = openForWriting(part);
        if (!out) return fail("couldn't write beside the log");
        std::string buf(1 << 20, '\0');
        bool ok = true;
        while (ok && (in.read(buf.data(), static_cast<std::streamsize>(buf.size())), in.gcount() > 0)) {
            const auto n = static_cast<size_t>(in.gcount());
            ok = std::fwrite(buf.data(), 1, n, out) == n;
            copied += n;
        }
        ok = toDisk(out) && ok && !in.bad();
        ok = std::fclose(out) == 0 && ok;
        if (!ok) return fail("couldn't write beside the log (is the disk full?)");
    }
    fs::permissions(part, fs::status(live, ec).permissions(), ec);
    const std::string signature = Tailer::signatureOf(fromPath(part));
    if (signature.empty()) return fail("couldn't read the shortened log back");
    if (!before(signature)) return fail("couldn't note the change in the database");
    if (fs::file_size(live, ec) != copied || ec) return fail("the game is writing to the log");
    fs::rename(part, live, ec);  // over the old one
    if (ec) return fail("couldn't put the shortened log in place: " + ec.message());
    return true;
}

}  // namespace eqb
