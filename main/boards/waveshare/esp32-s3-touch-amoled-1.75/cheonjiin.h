// 천지인 한글 입력 엔진 (범고 키패드) — 하드웨어·LVGL 의존 없음.
// 원본 규칙: beomgo/HANDOFF.md 8장. 웹 프로토타입(JS)의 동작을 그대로 옮겼다.
//
// 사용 예)
//   cheonjiin::Engine e;
//   e.press(cheonjiin::Key::GK); e.press(cheonjiin::Key::I); e.press(cheonjiin::Key::Dot);
//   e.text();  // "가" (UTF-8)
#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace cheonjiin {

// 키 배치 (HANDOFF 8장)
//   ㅣ   | ㆍ   | ㅡ
//   ㄱㅋ | ㄴㄹ | ㄷㅌ
//   ㅂㅍ | ㅅㅎ | ㅈㅊ
//   .,?! | ㅇㅁ | 띄우기
//   + 테두리: 지우기
enum class Key {
    I, Dot, Eu,          // 모음 획: ㅣ ㆍ ㅡ
    GK, NR, DT,          // ㄱ→ㅋ→ㄲ, ㄴ→ㄹ, ㄷ→ㅌ→ㄸ
    BP, SH, JC,          // ㅂ→ㅍ→ㅃ, ㅅ→ㅎ→ㅆ, ㅈ→ㅊ→ㅉ
    Punct, OM,           // . → , → ? → !,  ㅇ→ㅁ
    Space,               // 직전이 자음 키면 연타만 끊고, 아니면 빈칸
    Delete,              // 마지막 입력 1회 되돌리기
};

class Engine {
public:
    explicit Engine(std::size_t max_history = 256);

    void press(Key key);
    void clear();

    std::string text() const;       // 화면에 보일 전체 글 (확정 + 조합 중), UTF-8
    std::string committed() const;  // 확정된 부분만
    std::string composing() const;  // 조합 중인 글자 (밑줄·커서 표시용)
    bool empty() const;

private:
    struct State {
        std::u32string done;
        char32_t cho = 0;
        std::u32string v;   // 모음 획 문자열 (예: U"ㅣ·")
        char32_t jong = 0;
        char32_t jong2 = 0;
    };
    struct Snapshot {
        State s;
        int last;  // 직전 연타 키 (-1 = 없음)
        int cyc;
    };

    void snap();
    bool restore();
    void add_consonant(char32_t c);
    void add_vowel(char32_t stroke);
    void add_punct(char32_t p);
    void commit();
    std::u32string syllable() const;

    State s_;
    std::vector<Snapshot> hist_;
    std::size_t max_history_;
    int last_ = -1;
    int cyc_ = 0;
};

}  // namespace cheonjiin
