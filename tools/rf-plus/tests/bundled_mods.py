"""Generate a host test from the actual GP mod matcher and the Android mod definitions."""

from pathlib import Path
import sys

root = Path(__file__).resolve().parents[3]
source = (root / 'src/core/file_sys/bundled_mods.cpp').read_text(encoding='utf8')
mods = sorted((root / 'src/android/app/src/main/assets/bundled_mods').glob('*/*/mod.ini'))
assert mods
output = r'''
#include <cassert>
#include <cstdint>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>
using u32 = uint32_t;
'''
output += source[source.index('std::string Trim('):source.index('std::string Sha256Hex(')]
output += source[source.index('struct MatchedVariant'):source.index('void Survey(')]
output += r'''
int main() {
    int checked = 0;
    const auto test = [&](const std::string& text) {
        const auto ini = ReadIni(text);
        std::string header, code;
        for (const auto& [key,value] : ini) {
            if (key == "exheader") header = value;
            if (key == "code_hash") code = value;
        }
        assert(header.size() == 64 && code.size() == 64);
        const auto old = MatchVariant(ini, header, "");
        const auto fallback = MatchVariant(ini, "other", code);
        assert(old.matched && fallback.matched && old.bss == fallback.bss);
        assert(old.ips_file == fallback.ips_file);
        assert(!MatchVariant(ini, "other", "").matched);
        assert(!MatchVariant(ini, "other", "other").matched);
        for (const auto& [key,value] : ini) {
            if (key != "variant" && key != "code_variant") continue;
            std::string hash, file, bss;
            std::istringstream in{value};
            in >> hash >> file;
            const auto variant = key == "variant" ? MatchVariant(ini, hash, code)
                                                  : MatchVariant(ini, "other", hash);
            assert(variant.matched && variant.ips_file == (file == "-" ? "" : file));
            if (in >> bss) assert(variant.bss == std::stoul(bss, nullptr, 0));
        }
        ++checked;
    };
'''
for mod in mods:
    text = mod.read_text(encoding='utf8')
    assert ')gp"' not in text
    output += '    test(R"gp(' + text + ')gp");\n'
output += r'''
    const auto legacy = ReadIni("exheader = old\nbss = 1234\n");
    assert(MatchVariant(legacy, "old", "unrelated").bss == 1234);
    assert(!MatchVariant(legacy, "other", "").matched);
    std::cout << checked << " mods, variant priority, hash fallback and legacy checks passed\n";
}
'''
Path(sys.argv[1]).write_text(output, encoding='utf8')
