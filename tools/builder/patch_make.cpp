// Makes the patch that turns the recompiler's output into the optimised code (tools/post_codegen.py's result), so that a
// player's browser needn't run those tools for an hour:
//   patch_make <raw folder> <optimised folder> <image> <words file> <patch>
//
// The patch has nothing of the game in it, and this program refuses to write one that would. It is made of
//   - copies: from the player's own raw code, or from what has been put together before;
//   - words of the port's own source code (the words file, tools/builder/patch_words.py), spaces and punctuation;
//   - numbers of the game's data, as the place in the player's own image where they are read.
// Anything else (a number or a name found nowhere in the player's files) is an error.
//
// Format (little endian varints): "NBPATCH1", the words, the raw files' names in their order, then for every result file its
// name, size and operations: see Op. site/lib/patch.js applies it.
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace fs = std::filesystem;
using u8 = uint8_t;
using u32 = uint32_t;
using u64 = uint64_t;

// The low three bits of an operation's first number; the rest is its length, the word, or the place in the image
enum Op : u32 {
  kNear,     // a copy from the last copy's end on (a distance follows)
  kFar,      // a copy from any place (it follows)
  kWord,     // a word of ours
  kValue,    // the 32 bit number at a place of the image, as 0x and eight digits
  kAddress,  // that place's address, as 0x and eight digits
  kDigits,   // that place's address, its eight digits
  kNumber,   // the number at a place, its eight digits
  kHalf,     // the 16 bit number at a place, its four digits
};
constexpr u32 kBase = 0x82000000;  // the image's address

static std::string Read(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return {std::istreambuf_iterator<char>(f), {}};
}
static std::vector<std::string> Tree(const fs::path& root) {
  std::vector<std::string> names;
  for (const auto& e : fs::recursive_directory_iterator(root)) {
    const std::string x = e.path().extension().string();
    if (e.is_regular_file() && (x == ".cpp" || x == ".h" || x == ".inc")) names.push_back(fs::relative(e.path(), root).generic_string());
  }
  std::sort(names.begin(), names.end());
  return names;
}
static bool IsWord(char c) { return std::isalnum(u8(c)) || c == '_'; }

int main(int argc, char** argv) {
  if (argc != 6) return std::fprintf(stderr, "usage: patch_make <raw> <optimised> <image> <words> <patch>\n"), 2;
  const fs::path raw = argv[1], optimised = argv[2];
  std::string b;  // the raw files, then the results one after another: every copy's source
  const std::vector<std::string> raw_names = Tree(raw), names = Tree(optimised);
  for (const auto& n : raw_names) b += Read(raw / n);
  const size_t raw_size = b.size();
  std::vector<std::pair<size_t, size_t>> files;
  for (const auto& n : names) {
    const std::string t = Read(optimised / n);
    files.push_back({b.size(), t.size()});
    b += t;
  }
  if (b.size() >> 32) return std::fprintf(stderr, "too big\n"), 1;
  std::unordered_set<std::string> own;
  {
    std::ifstream f(argv[4]);
    for (std::string w; std::getline(f, w);) own.insert(w);
  }
  const std::string image = Read(argv[3]);
  std::printf("%zu raw files (%zu MB), %zu results (%zu MB), %zu words\n", raw_names.size(), raw_size >> 20, names.size(),
              (b.size() - raw_size) >> 20, own.size());

  constexpr int kWindow = 16;
  constexpr u32 kBits = 27;
  std::vector<u32> table(size_t(1) << kBits, 0);
  auto hash = [&](size_t p) {
    u64 x, y;
    std::memcpy(&x, &b[p], 8);
    std::memcpy(&y, &b[p + 8], 8);
    return u32((x * 0x9E3779B97F4A7C15ull ^ y * 0xC2B2AE3D27D4EB4Full) >> (64 - kBits));
  };
  for (size_t p = 0; p + kWindow <= raw_size; ++p) table[hash(p)] = u32(p + 1);

  struct Piece {
    u32 op, a, length;  // a: the source, the word's place in b, or the image's
  };
  std::vector<Piece> pieces;
  std::vector<size_t> starts;
  std::vector<size_t> foreign;  // pieces that are words, but none of ours
  size_t copied = 0, near_count = 0, far_count = 0;

  for (const auto& [begin, size] : files) {
    starts.push_back(pieces.size());
    const size_t end = begin + size;
    size_t t = begin, last = 0, indexed = begin;
    while (t < end) {
      size_t best = 0, from = 0;
      auto length = [&](size_t s) {
        size_t n = 0;
        while (t + n < end && b[s + n] == b[t + n]) ++n;  // (s < t: the source is there by the time it's copied)
        if (n && t + n < end && IsWord(b[t + n]) && IsWord(b[t + n - 1]))  // whole words only
          while (n && IsWord(b[t + n - 1])) --n;
        return n;
      };
      if (last) {  // an edit: the text goes on where the last copy ended, a little further on
        const size_t lo = last > 512 ? last - 512 : 0, hi = std::min(last + 6000, t);
        if (const size_t n = length(last); n >= 6) best = n, from = last;
        if (best < 40 && t + 12 <= end) {
          const std::string_view hay(&b[lo], hi - lo), needle(&b[t], 12);
          for (size_t at = hay.find(needle, last - lo), tries = 0; at != hay.npos && tries < 8; at = hay.find(needle, at + 1), ++tries)
            if (const size_t n = length(lo + at); n > best) best = n, from = lo + at;
          if (!best)
            if (const size_t at = hay.find(needle); at != hay.npos) best = length(lo + at), from = lo + at;
        }
      }
      if (best < 64 && t + kWindow <= end)
        if (const u32 c = table[hash(t)]; c && c - 1 < t)
          if (const size_t n = length(c - 1); n >= kWindow && n > best + 8) best = n, from = c - 1;
      if (best) {
        const bool near = last && from + 512 >= last && from <= last + 6000;
        pieces.push_back({near ? kNear : kFar, u32(from), u32(best)});
        (near ? near_count : far_count)++;
        copied += best;
        t += best;
        last = from + best;
      } else {
        size_t n = 1;
        if (IsWord(b[t])) {
          while (t + n < end && IsWord(b[t + n])) ++n;
        } else if (b[t] == ' ' || b[t] == '\t' || b[t] == '\n') {
          while (t + n < end && b[t + n] == b[t]) ++n;
        }
        const std::string w(&b[t], n);
        const bool ours = !IsWord(w[0]) || own.count(w);
        if (!ours) foreign.push_back(pieces.size());
        pieces.push_back({kWord, u32(t), u32(n)});
        t += n;
      }
      for (; indexed + kWindow <= t; ++indexed) table[hash(indexed)] = u32(indexed + 1);
    }
  }

  // The words that aren't ours: from the raw code, a number of the image or its place, or put together from such parts
  // and ours (a name of ours made for a function or a register of the game)
  std::unordered_map<std::string_view, u32> raw_words;
  for (size_t p = 0; p < raw_size;) {
    if (!IsWord(b[p])) { ++p; continue; }
    size_t n = 1;
    while (p + n < raw_size && IsWord(b[p + n])) ++n;
    raw_words.emplace(std::string_view(&b[p], n), u32(p));
    p += n;
  }
  std::unordered_map<u32, u32> data;
  for (size_t p = 0; p + 4 <= image.size(); p += 4)
    data.emplace(u32(u8(image[p])) << 24 | u8(image[p + 1]) << 16 | u8(image[p + 2]) << 8 | u8(image[p + 3]), u32(p));
  std::unordered_map<u32, u32> halves;
  for (size_t p = 0; p + 2 <= image.size(); p += 2) halves.emplace(u32(u8(image[p])) << 8 | u8(image[p + 1]), u32(p));
  size_t from_raw = 0, from_image = 0, joined = 0, refused = 0;
  std::map<std::string, int> refusals;
  auto hex = [](std::string_view w, u32& v) {
    if (w.size() != 8) return false;
    for (char c : w)
      if (!std::isdigit(u8(c)) && !(c >= 'A' && c <= 'F')) return false;
    v = u32(std::strtoul(std::string(w).c_str(), nullptr, 16));
    return true;
  };
  auto in_image = [&](u32 v) { return v >= kBase && v - kBase < image.size(); };
  // One part at b[at, at + n): what it can be, or false
  auto part = [&](size_t at, size_t n, Piece& p) {
    const std::string_view w(&b[at], n);
    u32 v;
    if (own.count(std::string(w))) return p = {kWord, u32(at), u32(n)}, true;
    // the tools' own labels, counted from one in each function
    if (n == 12 && w.substr(0, 9) == "loc_F0000" && hex(w.substr(4), v)) return p = {kWord, u32(at), u32(n)}, true;
    if (auto it = raw_words.find(w); it != raw_words.end()) return p = {kFar, it->second, u32(n)}, true;
    if (n == 10 && w[0] == '0' && w[1] == 'x' && hex(w.substr(2), v)) {
      if (in_image(v)) return p = {kAddress, v - kBase, 0}, true;
      if (auto it = data.find(v); it != data.end()) return p = {kValue, it->second, 0}, true;
    }
    if (hex(w, v) && in_image(v)) return p = {kDigits, v - kBase, 0}, true;
    if (hex(w, v))
      if (auto it = data.find(v); it != data.end()) return p = {kNumber, it->second, 0}, true;
    if (n == 4 && hex("0000" + std::string(w), v))
      if (auto it = halves.find(v); it != halves.end()) return p = {kHalf, it->second, 0}, true;
    return false;
  };
  std::unordered_map<std::string, std::vector<Piece>> made;
  auto make = [&](size_t at, size_t n) -> const std::vector<Piece>& {
    const std::string w(&b[at], n);
    auto [it, fresh] = made.try_emplace(w);
    if (!fresh) return it->second;
    // the fewest parts, each as long as possible first
    std::vector<int> best(n + 1, 99);
    std::vector<Piece> how(n + 1);
    std::vector<size_t> step(n + 1);
    best[n] = 0;
    for (size_t i = n; i-- > 0;)
      for (size_t m = n - i; m >= 1; --m) {
        Piece p;
        if (best[i + m] + 1 < best[i] && (m >= 2 || i + m == n || !std::isalpha(u8(w[i]))) && part(at + i, m, p))
          best[i] = best[i + m] + 1, how[i] = p, step[i] = m;
      }
    if (best[0] <= 5)
      for (size_t i = 0; i < n; i += step[i]) it->second.push_back(how[i]);
    return it->second;
  };
  std::vector<Piece> all;
  std::vector<size_t> new_starts;
  all.reserve(pieces.size() * 5 / 4);
  size_t next_foreign = 0, next_file = 0;
  for (size_t i = 0; i < pieces.size(); ++i) {
    while (next_file < starts.size() && starts[next_file] == i) new_starts.push_back(all.size()), ++next_file;
    if (next_foreign >= foreign.size() || foreign[next_foreign] != i) { all.push_back(pieces[i]); continue; }
    ++next_foreign;
    const auto& parts = make(pieces[i].a, pieces[i].length);
    if (parts.empty()) { ++refused, ++refusals[std::string(&b[pieces[i].a], pieces[i].length)]; continue; }
    (parts.size() > 1 ? joined : parts[0].op == kFar ? from_raw : from_image)++;
    all.insert(all.end(), parts.begin(), parts.end());
  }
  while (next_file < starts.size()) new_starts.push_back(all.size()), ++next_file;
  pieces.swap(all);
  starts.swap(new_starts);
  std::printf("%zu pieces: %zu near, %zu far (%zu MB), %zu names from the raw code, %zu from the image, %zu joined, %zu refused (%zu different)\n",
              pieces.size(), near_count, far_count, copied >> 20, from_raw, from_image, joined, refused, refusals.size());
  if (refused) {
    std::vector<std::pair<int, std::string>> worst;
    for (const auto& [w, n] : refusals) worst.push_back({n, w});
    std::sort(worst.rbegin(), worst.rend());
    for (size_t i = 0; i < worst.size() && i < 200; ++i) std::printf("  %d %s\n", worst[i].first, worst[i].second.c_str());
    std::fprintf(stderr, "not written: words that are neither ours nor in the player's files\n");
    return 1;
  }

  std::string out = "NBPATCH1";
  auto number = [&](u64 v) {
    for (; v >= 128; v >>= 7) out += char(v | 128);
    out += char(v);
  };
  auto text = [&](const std::string& s) { number(s.size()), out += s; };
  std::unordered_map<std::string, u32> counts, ids;
  for (const Piece& p : pieces)
    if (p.op == kWord) ++counts[std::string(&b[p.a], p.length)];
  std::vector<std::pair<u32, std::string>> words;
  for (const auto& [w, n] : counts) words.push_back({n, w});
  std::sort(words.begin(), words.end(), [](const auto& x, const auto& y) { return x.first != y.first ? x.first > y.first : x.second < y.second; });
  number(words.size());
  for (const auto& [n, w] : words) ids[w] = u32(ids.size()), text(w);
  number(raw_names.size());
  for (const auto& n : raw_names) text(n);
  number(names.size());
  for (size_t f = 0; f < names.size(); ++f) {
    const size_t stop = f + 1 < names.size() ? starts[f + 1] : pieces.size();
    text(names[f]);
    number(files[f].second);
    number(stop - starts[f]);
    size_t last = 0;
    for (size_t i = starts[f]; i < stop; ++i) {
      const Piece& p = pieces[i];
      if (p.op == kWord) { number(u64(ids[std::string(&b[p.a], p.length)]) << 3 | kWord); continue; }
      if (p.op >= kValue) { number(u64(p.a) << 3 | p.op); continue; }
      number(u64(p.length) << 3 | p.op);
      if (p.op == kNear) {
        const int64_t d = int64_t(p.a) - int64_t(last);
        number(d < 0 ? u64(-d) * 2 - 1 : u64(d) * 2);
      } else {
        number(p.a);
      }
      if (p.op == kNear || (p.op == kFar && p.length >= kWindow)) last = p.a + p.length;
    }
  }
  std::ofstream(argv[5], std::ios::binary) << out;
  std::printf("%s: %zu KB, %zu different words of ours\n", argv[5], out.size() >> 10, words.size());
  return 0;
}
