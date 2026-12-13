#include "cheonjiin.h"

namespace cheonjiin {
namespace {

const char32_t kCho[] = U"ㄱㄲㄴㄷㄸㄹㅁㅂㅃㅅㅆㅇㅈㅉㅊㅋㅌㅍㅎ";
const char32_t kJung[] = U"ㅏㅐㅑㅒㅓㅔㅕㅖㅗㅘㅙㅚㅛㅜㅝㅞㅟㅠㅡㅢㅣ";
// 종성 0번은 받침 없음
const char32_t kJong[] = U"\0ㄱㄲㄳㄴㄵㄶㄷㄹㄺㄻㄼㄽㄾㄿㅀㅁㅂㅄㅅㅆㅇㅈㅊㅋㅌㅍㅎ";
constexpr int kJongCount = 28;

constexpr char32_t kDot = U'·';
constexpr char32_t kDotDot = U'‥';  // 미완성 모음 "··"

struct VowelEntry { const char32_t* strokes; char32_t vowel; };
const VowelEntry kVowels[] = {
    {U"ㅣ", U'ㅣ'}, {U"ㅣ·", U'ㅏ'}, {U"ㅣ··", U'ㅑ'}, {U"·ㅣ", U'ㅓ'}, {U"··ㅣ", U'ㅕ'},
    {U"·ㅡ", U'ㅗ'}, {U"··ㅡ", U'ㅛ'}, {U"ㅡ·", U'ㅜ'}, {U"ㅡ··", U'ㅠ'}, {U"ㅡ", U'ㅡ'},
    {U"ㅡㅣ", U'ㅢ'}, {U"ㅣ·ㅣ", U'ㅐ'}, {U"ㅣ··ㅣ", U'ㅒ'}, {U"·ㅣㅣ", U'ㅔ'}, {U"··ㅣㅣ", U'ㅖ'},
    {U"·ㅡㅣ", U'ㅚ'}, {U"·ㅡㅣ·", U'ㅘ'}, {U"·ㅡㅣ·ㅣ", U'ㅙ'}, {U"ㅡ·ㅣ", U'ㅟ'}, {U"ㅡ··ㅣ", U'ㅝ'},
    {U"ㅡ··ㅣㅣ", U'ㅞ'}, {U"·", kDot}, {U"··", kDotDot},
};

struct CompEntry { char32_t a, b, out; };
const CompEntry kComp[] = {
    {U'ㄱ', U'ㅅ', U'ㄳ'}, {U'ㄴ', U'ㅈ', U'ㄵ'}, {U'ㄴ', U'ㅎ', U'ㄶ'}, {U'ㄹ', U'ㄱ', U'ㄺ'},
    {U'ㄹ', U'ㅁ', U'ㄻ'}, {U'ㄹ', U'ㅂ', U'ㄼ'}, {U'ㄹ', U'ㅅ', U'ㄽ'}, {U'ㄹ', U'ㅌ', U'ㄾ'},
    {U'ㄹ', U'ㅍ', U'ㄿ'}, {U'ㄹ', U'ㅎ', U'ㅀ'}, {U'ㅂ', U'ㅅ', U'ㅄ'},
};

// 키 → 연타 순서
const char32_t* const kGroups[] = {
    nullptr, nullptr, nullptr,       // I Dot Eu
    U"ㄱㅋㄲ", U"ㄴㄹ", U"ㄷㅌㄸ",
    U"ㅂㅍㅃ", U"ㅅㅎㅆ", U"ㅈㅊㅉ",
    U".,?!", U"ㅇㅁ",
};

std::size_t len32(const char32_t* s) { std::size_t n = 0; while (s[n]) ++n; return n; }

int index_of(const char32_t* table, std::size_t n, char32_t c) {
    for (std::size_t i = 0; i < n; ++i) if (table[i] == c) return static_cast<int>(i);
    return -1;
}

char32_t vowel_of(const std::u32string& strokes) {
    if (strokes.empty()) return 0;
    for (const auto& e : kVowels) if (strokes == e.strokes) return e.vowel;
    return 0;
}

bool is_real(const std::u32string& strokes) {
    char32_t v = vowel_of(strokes);
    return v && v != kDot && v != kDotDot;
}

char32_t comp(char32_t a, char32_t b) {
    for (const auto& e : kComp) if (e.a == a && e.b == b) return e.out;
    return 0;
}

bool can_be_jong(char32_t c) { return c && index_of(kJong + 1, kJongCount - 1, c) >= 0; }

void append_utf8(std::string& out, char32_t c) {
    if (c < 0x80) { out += static_cast<char>(c); }
    else if (c < 0x800) { out += static_cast<char>(0xC0 | (c >> 6)); out += static_cast<char>(0x80 | (c & 0x3F)); }
    else if (c < 0x10000) {
        out += static_cast<char>(0xE0 | (c >> 12)); out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (c & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (c >> 18)); out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((c >> 6) & 0x3F)); out += static_cast<char>(0x80 | (c & 0x3F));
    }
}

std::string to_utf8(const std::u32string& s) {
    std::string out;
    out.reserve(s.size() * 3);
    for (char32_t c : s) append_utf8(out, c);
    return out;
}

}  // namespace

Engine::Engine(std::size_t max_history) : max_history_(max_history ? max_history : 1) {}

void Engine::clear() { s_ = State{}; hist_.clear(); last_ = -1; cyc_ = 0; }

bool Engine::empty() const { return s_.done.empty() && !s_.cho && s_.v.empty(); }

void Engine::snap() {
    if (hist_.size() >= max_history_) hist_.erase(hist_.begin());
    hist_.push_back({s_, last_, cyc_});
}

bool Engine::restore() {
    if (hist_.empty()) return false;
    const Snapshot& h = hist_.back();
    s_ = h.s; last_ = h.last; cyc_ = h.cyc;
    hist_.pop_back();
    return true;
}

std::u32string Engine::syllable() const {
    char32_t vw = vowel_of(s_.v);
    if (s_.cho && is_real(s_.v)) {
        char32_t j = s_.jong2 ? comp(s_.jong, s_.jong2) : s_.jong;
        int ci = index_of(kCho, len32(kCho), s_.cho);
        int vi = index_of(kJung, len32(kJung), vw);
        int ji = j ? index_of(kJong + 1, kJongCount - 1, j) + 1 : 0;
        if (ci >= 0 && vi >= 0 && ji >= 0)
            return std::u32string(1, static_cast<char32_t>(0xAC00 + (ci * 21 + vi) * 28 + ji));
    }
    std::u32string out;
    if (s_.cho) out += s_.cho;
    if (vw) out += vw;
    return out;
}

void Engine::commit() {
    s_.done += syllable();
    s_.cho = 0; s_.v.clear(); s_.jong = 0; s_.jong2 = 0;
}

void Engine::add_consonant(char32_t c) {
    if (!s_.cho && s_.v.empty()) { s_.cho = c; return; }
    if (s_.v.empty() || !s_.cho || !is_real(s_.v)) { commit(); s_.cho = c; return; }
    if (!s_.jong) {
        if (can_be_jong(c)) s_.jong = c;          // ㄸ ㅃ ㅉ 는 받침 불가 → 다음 글자 초성
        else { commit(); s_.cho = c; }
        return;
    }
    if (!s_.jong2 && comp(s_.jong, c)) { s_.jong2 = c; return; }
    commit(); s_.cho = c;
}

void Engine::add_vowel(char32_t k) {
    if (s_.jong) {  // 받침 뒤 모음 → 받침(겹받침이면 뒤 자음)이 다음 글자 초성으로
        char32_t moved;
        if (s_.jong2) { moved = s_.jong2; s_.jong2 = 0; }
        else { moved = s_.jong; s_.jong = 0; }
        commit();
        s_.cho = moved;
        s_.v = std::u32string(1, k);
        return;
    }
    std::u32string next = s_.v + k;
    if (vowel_of(next)) { s_.v = next; return; }
    commit();
    s_.v = std::u32string(1, k);
}

void Engine::add_punct(char32_t p) {
    commit();
    s_.done += p;
}

void Engine::press(Key key) {
    const int k = static_cast<int>(key);
    switch (key) {
        case Key::Delete:
            restore();
            return;
        case Key::Space:
            snap();
            if (last_ >= 0 && last_ != static_cast<int>(Key::Punct)) {  // 자음 연타만 끊기
                last_ = -1; cyc_ = 0;
                return;
            }
            commit();
            s_.done += U' ';
            last_ = -1; cyc_ = 0;
            return;
        case Key::I: case Key::Dot: case Key::Eu: {
            snap();
            const char32_t stroke = key == Key::I ? U'ㅣ' : key == Key::Dot ? kDot : U'ㅡ';
            add_vowel(stroke);
            last_ = -1; cyc_ = 0;
            return;
        }
        default: break;
    }

    // 자음·구두점 키 (연타)
    const char32_t* group = kGroups[k];
    const int n = static_cast<int>(len32(group));
    int next = 0;
    if (last_ == k && !hist_.empty()) {
        // 직전과 같은 키 → 처음 누르기 전 상태로 돌아가서 다음 글자로 다시 적용
        next = (cyc_ + 1) % n;
        restore();
    }
    snap();
    if (key == Key::Punct) add_punct(group[next]);
    else add_consonant(group[next]);
    last_ = k;
    cyc_ = next;
}

std::string Engine::text() const { return to_utf8(s_.done + syllable()); }
std::string Engine::committed() const { return to_utf8(s_.done); }
std::string Engine::composing() const { return to_utf8(syllable()); }

}  // namespace cheonjiin
