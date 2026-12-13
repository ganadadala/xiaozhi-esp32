// 범고 화면 위 숨은 버튼 + 천지인 키패드 + 빠른 입력 + 글자 대답 말풍선 (1.75C 범고 전용)
// 스펙: beomgo-pet 저장소 beomgo/HANDOFF.md 7장(홈 화면 터치 영역), 8장(키패드), 9장(대답 방식)
//
// 모두 lv_layer_top() 위에 만든다. 홈 화면에는 아무것도 그리지 않고(투명 터치 영역만),
// 키패드·칩 목록·말풍선만 필요할 때 보인다.
// 모든 함수는 디스플레이 잠금(DisplayLockGuard) 안에서 부른다.
#pragma once

#include <lvgl.h>

#include <functional>
#include <memory>
#include <string>

#include "cheonjiin.h"

class LvglFont;

class BeomgoUi {
public:
    static BeomgoUi& GetInstance() {
        static BeomgoUi instance;
        return instance;
    }

    // SetupUI 끝에서 한 번 (잠금 안)
    // 글꼴은 shared_ptr 로 붙잡아 둔다: 그림 칸이 올라오면 테마가 글꼴을 바꾸면서 옛 글꼴 객체를 지운다
    // (2026-12-13 실기기: 날+ㅅ → '낤' 이 한글 글꼴에 없어 대체 글꼴로 가다가 지워진 글꼴을 불러 재부팅)
    void Setup(std::shared_ptr<LvglFont> text_font, std::shared_ptr<LvglFont> icon_font);

    // 키패드·빠른 입력으로 보낸 질문의 대답 한 문장 (잠금 안). 여러 번 오면 이어 붙인다
    void AppendReply(const char* text);
    void HideReply();

    // 키패드·칩 목록이 얼굴을 다 가릴 때 true. 얼굴 GIF 를 멈춰서 키 반응을 빠르게 (2026-12-13 실기기: 키가 매우 느림)
    void OnFaceCovered(std::function<void(bool covered)> callback) { on_face_covered_ = std::move(callback); }

private:
    BeomgoUi() = default;
    std::function<void(bool)> on_face_covered_;
    void UpdateFaceCovered();

    // 홈
    lv_obj_t* home_ = nullptr;
    lv_obj_t* hint_ = nullptr;
    lv_timer_t* hint_timer_ = nullptr;
    int hint_step_ = 0;

    // 키패드
    lv_obj_t* keypad_ = nullptr;
    lv_obj_t* input_box_ = nullptr;
    lv_obj_t* committed_label_ = nullptr;
    lv_obj_t* composing_label_ = nullptr;
    lv_obj_t* cursor_ = nullptr;
    lv_timer_t* cursor_timer_ = nullptr;
    cheonjiin::Engine engine_;

    // 빠른 입력
    lv_obj_t* chips_ = nullptr;

    // 대답 말풍선
    lv_obj_t* reply_ = nullptr;
    lv_obj_t* reply_label_ = nullptr;
    lv_timer_t* reply_timer_ = nullptr;
    std::string reply_text_;
    bool reply_fresh_ = true;  // 다음 AppendReply 가 새 대답의 시작인지

    // 글꼴 (그림 칸의 beomgo_ko_*.bin, 없으면 테마 글꼴)
    std::shared_ptr<LvglFont> theme_text_font_holder_;
    std::shared_ptr<LvglFont> icon_font_holder_;
    const lv_font_t* theme_text_font_ = nullptr;
    const lv_font_t* icon_font_ = nullptr;
    std::unique_ptr<LvglFont> ko30_;
    std::unique_ptr<LvglFont> ko22_;
    bool fonts_loaded_ = false;
    const lv_font_t* Font30();
    const lv_font_t* Font22();
    void LoadFonts();

    void CreateHome();
    void StartHint();
    void OnHomeClicked(lv_point_t p);

    void CreateKeypad();
    void OpenKeypad();
    void CloseKeypad();
    void OnKey(int index);
    void OnSend();
    void RefreshInput();

    void CreateChips();
    void OpenChips();
    void CloseChips();

    void CreateReply();
    void Send(const std::string& text);

    lv_obj_t* MakeRoundButton(lv_obj_t* parent, int x, int y, const char* symbol, lv_color_t bg);
};
