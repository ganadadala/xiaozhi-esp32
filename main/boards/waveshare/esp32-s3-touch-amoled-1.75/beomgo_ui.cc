#include "beomgo_ui.h"

#include <esp_log.h>
#include <material_symbols.h>

#include <cmath>
#include <cstdint>

#include "application.h"
#include "assets.h"
#include "lvgl_font.h"

#define TAG "BeomgoUi"

namespace {

constexpr int kScreen = 466;
constexpr int kCenter = kScreen / 2;

// HANDOFF 7장: 숨은 버튼. 스펙은 (382,130)/(85,130) 지름 ~90 이었으나 2026-12-13 실기기에서
// 오른쪽 무늬를 눌러도 (440,156)·(406,187) 처럼 아래·오른쪽으로 찍혀 말하기로 잡힘.
// 기기 얼굴 GIF 의 흰 무늬도 (395,140)·(70,140) 쯤에 더 크다 → 중심을 옮기고 반지름을 넓힘
constexpr int kKeypadSpotX = 400, kKeypadSpotY = 145;  // 오른쪽 흰 무늬 → 키패드
constexpr int kChipsSpotX = 66, kChipsSpotY = 145;     // 왼쪽 흰 무늬 → 빠른 입력
constexpr int kSpotRadius = 65;

// HANDOFF 8장: 키패드 레이아웃
constexpr int kInputX = 96, kInputY = 58, kInputW = 274, kInputH = 58;
constexpr int kGridX = 88, kGridY = 128, kGridW = 290, kGridH = 272, kGap = 7;
constexpr int kKeyW = (kGridW - kGap * 2) / 3;  // 92
constexpr int kKeyH = (kGridH - kGap * 3) / 4;  // 62
constexpr int kEdgeButton = 56;                 // 테두리 버튼 지름 (좌표는 왼쪽 위)
constexpr int kCloseX = 22, kCloseY = 205;
constexpr int kDeleteX = 390, kDeleteY = 172;
constexpr int kSendX = 390, kSendY = 240;

constexpr size_t kMaxChars = 80;  // 입력창 글자 수 제한 (지우기 기록 메모리도 이걸로 묶임)

const lv_color_t kBg = lv_color_hex(0x000000);
const lv_color_t kKey = lv_color_hex(0x262626);
const lv_color_t kKeyPressed = lv_color_hex(0x4A4A4A);
const lv_color_t kText = lv_color_hex(0xFFFFFF);
const lv_color_t kDim = lv_color_hex(0x9A9A9A);
const lv_color_t kAccent = lv_color_hex(0x19B5A5);  // 듣는 중 링과 같은 청록
const lv_color_t kEdge = lv_color_hex(0x383838);

struct KeyDef {
    const char* label;
    cheonjiin::Key key;
    bool small;
};
const KeyDef kKeys[12] = {
    {"ㅣ", cheonjiin::Key::I, false},     {"ㆍ", cheonjiin::Key::Dot, false},
    {"ㅡ", cheonjiin::Key::Eu, false},    {"ㄱㅋ", cheonjiin::Key::GK, false},
    {"ㄴㄹ", cheonjiin::Key::NR, false},  {"ㄷㅌ", cheonjiin::Key::DT, false},
    {"ㅂㅍ", cheonjiin::Key::BP, false},  {"ㅅㅎ", cheonjiin::Key::SH, false},
    {"ㅈㅊ", cheonjiin::Key::JC, false},  {".,?!", cheonjiin::Key::Punct, false},
    {"ㅇㅁ", cheonjiin::Key::OM, false},  {"띄우기", cheonjiin::Key::Space, true},
};

// HANDOFF 7장 빠른 입력 칩
const char* const kChips[] = {
    "오늘 일정 알려줘", "내일 7시에 깨워줘", "거실 에어컨 꺼줘", "지금 날씨 어때?", "고마워 범고야",
};

// ── 글꼴에 없는 한글 완성형을 화면에서만 풀어 쓰기 ──
// 키패드 글꼴은 완성형 2350자뿐이라 조합 중 '낤'(날+ㅅ) 같은 모양이 빈칸으로 보였다 (2026-12-13 실기기).
// 없는 글자는 '날ㅅ' 처럼 받침을 떼어 보이고, 그래도 없으면 자모로 푼다. 서버로 보내는 글은 그대로.
const char32_t kChoJamo[19] = {0x3131, 0x3132, 0x3134, 0x3137, 0x3138, 0x3139, 0x3141, 0x3142, 0x3143, 0x3145,
                               0x3146, 0x3147, 0x3148, 0x3149, 0x314A, 0x314B, 0x314C, 0x314D, 0x314E};
const char32_t kJongJamo[28] = {0,      0x3131, 0x3132, 0x3133, 0x3134, 0x3135, 0x3136, 0x3137, 0x3139, 0x313A,
                                0x313B, 0x313C, 0x313D, 0x313E, 0x313F, 0x3140, 0x3141, 0x3142, 0x3144, 0x3145,
                                0x3146, 0x3147, 0x3148, 0x314A, 0x314B, 0x314C, 0x314D, 0x314E};
// 겹받침 → (앞 받침 번호, 뒤 자음 자모)
int CompoundFirst(int jong, char32_t* second) {
    switch (jong) {
        case 3: *second = 0x3145; return 1;    // ㄳ = ㄱ+ㅅ
        case 5: *second = 0x3148; return 4;    // ㄵ = ㄴ+ㅈ
        case 6: *second = 0x314E; return 4;    // ㄶ = ㄴ+ㅎ
        case 9: *second = 0x3131; return 8;    // ㄺ
        case 10: *second = 0x3141; return 8;   // ㄻ
        case 11: *second = 0x3142; return 8;   // ㄼ
        case 12: *second = 0x3145; return 8;   // ㄽ
        case 13: *second = 0x314C; return 8;   // ㄾ
        case 14: *second = 0x314D; return 8;   // ㄿ
        case 15: *second = 0x314E; return 8;   // ㅀ
        case 18: *second = 0x3145; return 17;  // ㅄ = ㅂ+ㅅ
        default: return -1;
    }
}

bool HasGlyph(const lv_font_t* font, char32_t cp) {
    if (font == nullptr || font->get_glyph_dsc == nullptr) return true;
    lv_font_glyph_dsc_t dsc{};
    return font->get_glyph_dsc(font, &dsc, cp, 0);  // 대체 글꼴은 안 본다
}

void AppendUtf8(std::string& out, char32_t cp) {
    if (cp < 0x80) {
        out += (char)cp;
    } else if (cp < 0x800) {
        out += (char)(0xC0 | (cp >> 6));
        out += (char)(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += (char)(0xE0 | (cp >> 12));
        out += (char)(0x80 | ((cp >> 6) & 0x3F));
        out += (char)(0x80 | (cp & 0x3F));
    } else {
        out += (char)(0xF0 | (cp >> 18));
        out += (char)(0x80 | ((cp >> 12) & 0x3F));
        out += (char)(0x80 | ((cp >> 6) & 0x3F));
        out += (char)(0x80 | (cp & 0x3F));
    }
}

void AppendHangulForFont(std::string& out, const lv_font_t* font, char32_t cp) {
    if (cp < 0xAC00 || cp > 0xD7A3 || HasGlyph(font, cp)) {
        AppendUtf8(out, cp);
        return;
    }
    int idx = cp - 0xAC00;
    int cho = idx / (21 * 28), jung = (idx / 28) % 21, jong = idx % 28;
    char32_t base = 0xAC00 + (cho * 21 + jung) * 28;
    if (jong != 0) {
        char32_t second = 0;
        int first = CompoundFirst(jong, &second);
        if (first > 0 && HasGlyph(font, base + first)) {  // 낤 → 날ㅅ
            AppendUtf8(out, base + first);
            AppendUtf8(out, second);
            return;
        }
        if (HasGlyph(font, base)) {  // 받침을 떼어 낸다
            AppendUtf8(out, base);
            AppendUtf8(out, kJongJamo[jong]);
            return;
        }
    }
    AppendUtf8(out, kChoJamo[cho]);  // 마지막: 자모로
    AppendUtf8(out, 0x314F + jung);
    if (jong != 0) AppendUtf8(out, kJongJamo[jong]);
}

std::string ForDisplay(const std::string& s, const lv_font_t* font) {
    std::string out;
    out.reserve(s.size() + 8);
    for (size_t i = 0; i < s.size();) {
        unsigned char c = s[i];
        int len = c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : (c >> 3) == 0x1E ? 4 : 1;
        if (i + len > s.size()) len = 1;
        char32_t cp = len == 1 ? c : len == 2 ? (c & 0x1F) : len == 3 ? (c & 0x0F) : (c & 0x07);
        for (int k = 1; k < len; k++) cp = (cp << 6) | (s[i + k] & 0x3F);
        if (len == 3) {
            AppendHangulForFont(out, font, cp);
        } else {
            out.append(s, i, len);
        }
        i += len;
    }
    return out;
}

size_t Utf8Length(const std::string& s) {
    size_t n = 0;
    for (unsigned char c : s) {
        if ((c & 0xC0) != 0x80) n++;
    }
    return n;
}

std::string Trim(const std::string& s) {
    size_t b = s.find_first_not_of(' ');
    if (b == std::string::npos) return "";
    size_t e = s.find_last_not_of(' ');
    return s.substr(b, e - b + 1);
}

void NoScroll(lv_obj_t* obj) {
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
}

lv_obj_t* MakePlain(lv_obj_t* parent) {
    lv_obj_t* obj = lv_obj_create(parent);
    lv_obj_set_style_pad_all(obj, 0, 0);
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_style_radius(obj, 0, 0);
    lv_obj_set_style_shadow_width(obj, 0, 0);
    NoScroll(obj);
    return obj;
}

lv_obj_t* MakeFullScreenLayer() {
    lv_obj_t* layer = MakePlain(lv_layer_top());
    lv_obj_set_pos(layer, 0, 0);
    lv_obj_set_size(layer, kScreen, kScreen);
    lv_obj_set_style_bg_color(layer, kBg, 0);
    lv_obj_set_style_bg_opa(layer, LV_OPA_COVER, 0);
    lv_obj_add_flag(layer, LV_OBJ_FLAG_HIDDEN);
    return layer;
}

}  // namespace

// ───────────────────────── 글꼴 ─────────────────────────

void BeomgoUi::LoadFonts() {
    if (fonts_loaded_) return;
    auto& assets = Assets::GetInstance();
    if (!assets.partition_valid()) return;  // 그림 칸이 아직이면 다음에 다시
    fonts_loaded_ = true;
    void* ptr = nullptr;
    size_t size = 0;
    if (assets.GetAssetData("beomgo_ko_30.bin", ptr, size)) {
        ko30_ = std::make_unique<LvglCBinFont>(ptr);
        if (ko30_->font() == nullptr) ko30_.reset();
    }
    if (assets.GetAssetData("beomgo_ko_22.bin", ptr, size)) {
        ko22_ = std::make_unique<LvglCBinFont>(ptr);
        if (ko22_->font() == nullptr) ko22_.reset();
    }
    // 한글 글꼴에 없는 글자(이모지·한자 등)는 테마 글꼴로
    if (ko30_) ko30_->SetFallback(theme_text_font_);
    if (ko22_) ko22_->SetFallback(theme_text_font_);
    ESP_LOGI(TAG, "keypad fonts: 30=%s 22=%s", ko30_ ? "ok" : "missing", ko22_ ? "ok" : "missing");
}

const lv_font_t* BeomgoUi::Font30() {
    LoadFonts();
    return ko30_ ? ko30_->font() : theme_text_font_;
}

const lv_font_t* BeomgoUi::Font22() {
    LoadFonts();
    if (ko22_) return ko22_->font();
    return ko30_ ? ko30_->font() : theme_text_font_;
}

// ───────────────────────── 홈 (숨은 버튼) ─────────────────────────

void BeomgoUi::Setup(std::shared_ptr<LvglFont> text_font, std::shared_ptr<LvglFont> icon_font) {
    theme_text_font_holder_ = text_font;
    icon_font_holder_ = icon_font;
    theme_text_font_ = text_font ? text_font->font() : nullptr;
    icon_font_ = icon_font ? icon_font->font() : nullptr;
    CreateHome();
    StartHint();
}

void BeomgoUi::CreateHome() {
    // 화면 전체 투명 터치 영역. 아무것도 그리지 않는다
    home_ = MakePlain(lv_layer_top());
    lv_obj_set_pos(home_, 0, 0);
    lv_obj_set_size(home_, kScreen, kScreen);
    lv_obj_set_style_bg_opa(home_, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(home_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(
        home_,
        [](lv_event_t* e) {
            lv_point_t p{};
            lv_indev_t* indev = lv_indev_active();
            if (indev == nullptr) return;
            lv_indev_get_point(indev, &p);
            BeomgoUi::GetInstance().OnHomeClicked(p);
        },
        LV_EVENT_CLICKED, nullptr);
}

void BeomgoUi::OnHomeClicked(lv_point_t p) {
    auto within = [&](int cx, int cy, int r) {
        int dx = p.x - cx, dy = p.y - cy;
        return dx * dx + dy * dy <= r * r;
    };
    if (reply_ != nullptr && !lv_obj_has_flag(reply_, LV_OBJ_FLAG_HIDDEN)) {
        // 말풍선이 떠 있으면 첫 터치는 말풍선 닫기
        HideReply();
        return;
    }
    if (within(kKeypadSpotX, kKeypadSpotY, kSpotRadius)) {
        ESP_LOGI(TAG, "touch (%d,%d) -> keypad", (int)p.x, (int)p.y);
        OpenKeypad();
    } else if (within(kChipsSpotX, kChipsSpotY, kSpotRadius)) {
        ESP_LOGI(TAG, "touch (%d,%d) -> quick input", (int)p.x, (int)p.y);
        OpenChips();
    } else if (within(kCenter, kCenter, kCenter)) {
        ESP_LOGI(TAG, "touch (%d,%d) -> talk", (int)p.x, (int)p.y);
        Application::GetInstance().ToggleChatState();
    }
}

void BeomgoUi::StartHint() {
    // 부팅할 때 한 번, 오른쪽 흰 무늬를 살짝 반짝여 키패드 자리를 알려 준다
    hint_ = MakePlain(lv_layer_top());
    lv_obj_set_size(hint_, 100, 100);
    lv_obj_set_pos(hint_, kKeypadSpotX - 50, kKeypadSpotY - 50);
    lv_obj_set_style_radius(hint_, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(hint_, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(hint_, LV_OPA_TRANSP, 0);
    lv_obj_remove_flag(hint_, LV_OBJ_FLAG_CLICKABLE);
    hint_step_ = 0;
    hint_timer_ = lv_timer_create(
        [](lv_timer_t* t) {
            auto& ui = BeomgoUi::GetInstance();
            // 0~59: 기다림(약 6초, 얼굴이 뜰 때까지) / 60~99: 두 번 밝아졌다 어두워짐
            int s = ui.hint_step_++;
            if (s < 60) return;
            int k = (s - 60) % 20;
            int opa = (k < 10 ? k : 20 - k) * 10;  // 0..100
            lv_obj_set_style_bg_opa(ui.hint_, (lv_opa_t)opa, 0);
            if (s >= 100) {
                lv_timer_delete(t);
                ui.hint_timer_ = nullptr;
                lv_obj_delete(ui.hint_);
                ui.hint_ = nullptr;
            }
        },
        100, nullptr);
}

lv_obj_t* BeomgoUi::MakeRoundButton(lv_obj_t* parent, int x, int y, const char* symbol, lv_color_t bg) {
    lv_obj_t* btn = MakePlain(parent);
    lv_obj_set_pos(btn, x, y);
    lv_obj_set_size(btn, kEdgeButton, kEdgeButton);
    lv_obj_set_style_radius(btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(btn, bg, 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(btn, kKeyPressed, LV_STATE_PRESSED);
    lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t* label = lv_label_create(btn);
    lv_label_set_text(label, symbol);
    lv_obj_set_style_text_color(label, kText, 0);
    if (icon_font_) lv_obj_set_style_text_font(label, icon_font_, 0);
    lv_obj_center(label);
    return btn;
}

// ───────────────────────── 키패드 ─────────────────────────

void BeomgoUi::CreateKeypad() {
    keypad_ = MakeFullScreenLayer();
    const lv_font_t* f30 = Font30();
    const lv_font_t* f22 = Font22();

    // 입력창: 오른쪽 정렬, 넘치면 앞부분이 잘린다 (끝부분이 보이게)
    input_box_ = MakePlain(keypad_);
    lv_obj_set_pos(input_box_, kInputX, kInputY);
    lv_obj_set_size(input_box_, kInputW, kInputH);
    lv_obj_set_style_radius(input_box_, 12, 0);
    lv_obj_set_style_bg_color(input_box_, lv_color_hex(0x141414), 0);
    lv_obj_set_style_bg_opa(input_box_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(input_box_, 2, 0);
    lv_obj_set_style_border_color(input_box_, kEdge, 0);
    lv_obj_set_style_clip_corner(input_box_, true, 0);

    cursor_ = MakePlain(input_box_);
    lv_obj_set_size(cursor_, 3, 34);
    lv_obj_set_style_bg_color(cursor_, kAccent, 0);
    lv_obj_set_style_bg_opa(cursor_, LV_OPA_COVER, 0);
    lv_obj_align(cursor_, LV_ALIGN_RIGHT_MID, -10, 0);

    composing_label_ = lv_label_create(input_box_);
    lv_obj_set_style_text_font(composing_label_, f30, 0);
    lv_obj_set_style_text_color(composing_label_, kText, 0);
    lv_obj_set_style_text_decor(composing_label_, LV_TEXT_DECOR_UNDERLINE, 0);
    lv_label_set_long_mode(composing_label_, LV_LABEL_LONG_MODE_CLIP);
    lv_label_set_text(composing_label_, "");

    committed_label_ = lv_label_create(input_box_);
    lv_obj_set_style_text_font(committed_label_, f30, 0);
    lv_obj_set_style_text_color(committed_label_, kText, 0);
    lv_label_set_long_mode(committed_label_, LV_LABEL_LONG_MODE_CLIP);
    lv_label_set_text(committed_label_, "");

    cursor_timer_ = lv_timer_create(
        [](lv_timer_t*) {
            auto& ui = BeomgoUi::GetInstance();
            if (lv_obj_has_flag(ui.cursor_, LV_OBJ_FLAG_HIDDEN)) {
                lv_obj_remove_flag(ui.cursor_, LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_add_flag(ui.cursor_, LV_OBJ_FLAG_HIDDEN);
            }
        },
        530, nullptr);
    lv_timer_pause(cursor_timer_);

    // 3×4 키
    for (int i = 0; i < 12; i++) {
        int col = i % 3, row = i / 3;
        lv_obj_t* key = MakePlain(keypad_);
        lv_obj_set_pos(key, kGridX + col * (kKeyW + kGap), kGridY + row * (kKeyH + kGap));
        lv_obj_set_size(key, kKeyW, kKeyH);
        lv_obj_set_style_radius(key, 10, 0);
        lv_obj_set_style_bg_color(key, kKey, 0);
        lv_obj_set_style_bg_opa(key, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(key, kKeyPressed, LV_STATE_PRESSED);
        lv_obj_add_flag(key, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_t* label = lv_label_create(key);
        lv_label_set_text(label, kKeys[i].label);
        lv_obj_set_style_text_font(label, kKeys[i].small ? f22 : f30, 0);
        lv_obj_set_style_text_color(label, kText, 0);
        lv_obj_center(label);
        // 누르는 순간 바로 입력 (연타가 빠르게 먹도록 CLICKED 대신 PRESSED)
        lv_obj_add_event_cb(
            key, [](lv_event_t* e) {
                BeomgoUi::GetInstance().OnKey((int)(intptr_t)lv_event_get_user_data(e));
            },
            LV_EVENT_PRESSED, (void*)(intptr_t)i);
    }

    // 테두리 버튼: 닫기 / 지우기 / 보내기(강조색)
    lv_obj_t* close = MakeRoundButton(keypad_, kCloseX, kCloseY, MATERIAL_SYMBOLS_CLOSE, kEdge);
    lv_obj_add_event_cb(
        close, [](lv_event_t*) { BeomgoUi::GetInstance().CloseKeypad(); }, LV_EVENT_CLICKED, nullptr);
    lv_obj_t* del = MakeRoundButton(keypad_, kDeleteX, kDeleteY, MATERIAL_SYMBOLS_ARROW_BACK, kEdge);
    lv_obj_add_event_cb(
        del, [](lv_event_t*) { BeomgoUi::GetInstance().OnKey(-1); }, LV_EVENT_PRESSED, nullptr);
    lv_obj_t* send = MakeRoundButton(keypad_, kSendX, kSendY, MATERIAL_SYMBOLS_ARROW_UPWARD, kAccent);
    lv_obj_add_event_cb(
        send, [](lv_event_t*) { BeomgoUi::GetInstance().OnSend(); }, LV_EVENT_CLICKED, nullptr);
}

void BeomgoUi::OpenKeypad() {
    if (keypad_ == nullptr) CreateKeypad();
    engine_.clear();
    RefreshInput();
    lv_obj_remove_flag(keypad_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(keypad_);
    if (reply_ != nullptr) lv_obj_move_foreground(reply_);  // 대답이 떠 있으면 그 위에
    lv_timer_resume(cursor_timer_);
    UpdateFaceCovered();
}

void BeomgoUi::UpdateFaceCovered() {
    bool covered = (keypad_ != nullptr && !lv_obj_has_flag(keypad_, LV_OBJ_FLAG_HIDDEN)) ||
                   (chips_ != nullptr && !lv_obj_has_flag(chips_, LV_OBJ_FLAG_HIDDEN));
    // 키패드로 쓰는 동안은 마이크로 대화하지 않는다 (2026-12-13 실기기: 열어 둔 사이 혼잣말에 소리로 대답함)
    if (covered) Application::GetInstance().QuietForTyping();
    if (on_face_covered_) on_face_covered_(covered);
}

void BeomgoUi::CloseKeypad() {
    if (keypad_ == nullptr) return;
    lv_obj_add_flag(keypad_, LV_OBJ_FLAG_HIDDEN);
    lv_timer_pause(cursor_timer_);
    UpdateFaceCovered();
}

void BeomgoUi::OnKey(int index) {
    if (index < 0) {
        engine_.press(cheonjiin::Key::Delete);
    } else {
        if (Utf8Length(engine_.text()) >= kMaxChars && kKeys[index].key != cheonjiin::Key::Space) {
            // 너무 길면 더 받지 않는다 (같은 키 연타는 글자 수가 그대로라 허용)
            std::string before = engine_.text();
            engine_.press(kKeys[index].key);
            if (Utf8Length(engine_.text()) > Utf8Length(before)) {
                engine_.press(cheonjiin::Key::Delete);
            }
        } else {
            engine_.press(kKeys[index].key);
        }
    }
    RefreshInput();
}

void BeomgoUi::RefreshInput() {
    const lv_font_t* f30 = Font30();
    lv_label_set_text(committed_label_, ForDisplay(engine_.committed(), f30).c_str());
    lv_label_set_text(composing_label_, ForDisplay(engine_.composing(), f30).c_str());
    // 커서 왼쪽에 조합 중 글자, 그 왼쪽에 확정된 글. 넘치는 앞부분은 상자 밖으로 잘린다
    lv_obj_update_layout(input_box_);
    lv_obj_align_to(composing_label_, cursor_, LV_ALIGN_OUT_LEFT_MID, -2, 0);
    lv_obj_align_to(committed_label_, composing_label_, LV_ALIGN_OUT_LEFT_MID, 0, 0);
    lv_obj_remove_flag(cursor_, LV_OBJ_FLAG_HIDDEN);
    if (cursor_timer_) lv_timer_reset(cursor_timer_);
}

void BeomgoUi::OnSend() {
    std::string text = Trim(engine_.text());
    if (text.empty()) return;
    CloseKeypad();
    engine_.clear();
    Send(text);
}

// ───────────────────────── 빠른 입력 ─────────────────────────

void BeomgoUi::CreateChips() {
    chips_ = MakeFullScreenLayer();
    const lv_font_t* f22 = Font22();
    constexpr int kChipW = 300, kChipH = 50, kChipGap = 10;
    const int n = sizeof(kChips) / sizeof(kChips[0]);
    const int top = (kScreen - (n * kChipH + (n - 1) * kChipGap)) / 2;
    for (int i = 0; i < n; i++) {
        lv_obj_t* chip = MakePlain(chips_);
        lv_obj_set_pos(chip, (kScreen - kChipW) / 2 + 20, top + i * (kChipH + kChipGap));
        lv_obj_set_size(chip, kChipW, kChipH);
        lv_obj_set_style_radius(chip, kChipH / 2, 0);
        lv_obj_set_style_bg_color(chip, kKey, 0);
        lv_obj_set_style_bg_opa(chip, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(chip, kKeyPressed, LV_STATE_PRESSED);
        lv_obj_set_style_border_width(chip, 2, 0);
        lv_obj_set_style_border_color(chip, kAccent, 0);
        lv_obj_add_flag(chip, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_t* label = lv_label_create(chip);
        lv_label_set_text(label, kChips[i]);
        lv_obj_set_style_text_font(label, f22, 0);
        lv_obj_set_style_text_color(label, kText, 0);
        lv_obj_center(label);
        lv_obj_add_event_cb(
            chip,
            [](lv_event_t* e) {
                auto& ui = BeomgoUi::GetInstance();
                ui.CloseChips();
                ui.Send(kChips[(int)(intptr_t)lv_event_get_user_data(e)]);
            },
            LV_EVENT_CLICKED, (void*)(intptr_t)i);
    }
    lv_obj_t* close = MakeRoundButton(chips_, kCloseX, kCloseY, MATERIAL_SYMBOLS_CLOSE, kEdge);
    lv_obj_add_event_cb(
        close, [](lv_event_t*) { BeomgoUi::GetInstance().CloseChips(); }, LV_EVENT_CLICKED, nullptr);
}

void BeomgoUi::OpenChips() {
    if (chips_ == nullptr) CreateChips();
    lv_obj_remove_flag(chips_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(chips_);
    if (reply_ != nullptr) lv_obj_move_foreground(reply_);
    UpdateFaceCovered();
}

void BeomgoUi::CloseChips() {
    if (chips_ != nullptr) lv_obj_add_flag(chips_, LV_OBJ_FLAG_HIDDEN);
    UpdateFaceCovered();
}

// ───────────────────────── 보내기 + 글자 대답 ─────────────────────────

void BeomgoUi::Send(const std::string& text) {
    ESP_LOGI(TAG, "send text: %s", text.c_str());
    HideReply();
    reply_fresh_ = true;
    Application::GetInstance().SendTextQuery(text);
}

void BeomgoUi::CreateReply() {
    // 얼굴 아래쪽에 겹치는 말풍선. 길면 손가락으로 올려 본다. 누르면 닫힘
    reply_ = MakePlain(lv_layer_top());
    lv_obj_set_size(reply_, 360, LV_SIZE_CONTENT);
    lv_obj_set_style_max_height(reply_, 190, 0);
    lv_obj_align(reply_, LV_ALIGN_BOTTOM_MID, 0, -40);
    lv_obj_set_style_radius(reply_, 20, 0);
    lv_obj_set_style_bg_color(reply_, lv_color_hex(0x101820), 0);
    lv_obj_set_style_bg_opa(reply_, LV_OPA_90, 0);
    lv_obj_set_style_border_width(reply_, 2, 0);
    lv_obj_set_style_border_color(reply_, kAccent, 0);
    lv_obj_set_style_pad_all(reply_, 14, 0);
    lv_obj_add_flag(reply_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(reply_, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_flag(reply_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(reply_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(
        reply_, [](lv_event_t*) { BeomgoUi::GetInstance().HideReply(); }, LV_EVENT_SHORT_CLICKED,
        nullptr);

    reply_label_ = lv_label_create(reply_);
    lv_obj_set_width(reply_label_, lv_pct(100));
    lv_label_set_long_mode(reply_label_, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_font(reply_label_, Font22(), 0);
    lv_obj_set_style_text_color(reply_label_, kText, 0);
    lv_obj_set_style_text_align(reply_label_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_line_space(reply_label_, 4, 0);
}

void BeomgoUi::AppendReply(const char* text) {
    if (text == nullptr || text[0] == '\0') return;
    ESP_LOGI(TAG, "reply bubble: %s", text);
    if (reply_ == nullptr) CreateReply();
    if (reply_fresh_) {
        reply_text_.clear();
        reply_fresh_ = false;
    }
    if (!reply_text_.empty()) reply_text_ += " ";
    reply_text_ += text;
    lv_label_set_text(reply_label_, ForDisplay(reply_text_, Font22()).c_str());
    lv_obj_remove_flag(reply_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(reply_);
    lv_obj_scroll_to_y(reply_, 0, LV_ANIM_OFF);

    // 읽을 시간: 8초 + 글자당 0.15초 (최대 40초). 새 문장이 오면 다시 잰다
    uint32_t ms = 8000 + 150 * Utf8Length(reply_text_);
    if (ms > 40000) ms = 40000;
    if (reply_timer_ == nullptr) {
        reply_timer_ = lv_timer_create(
            [](lv_timer_t*) { BeomgoUi::GetInstance().HideReply(); }, ms, nullptr);
    } else {
        lv_timer_set_period(reply_timer_, ms);
        lv_timer_reset(reply_timer_);
        lv_timer_resume(reply_timer_);
    }
}

void BeomgoUi::HideReply() {
    if (reply_ != nullptr) lv_obj_add_flag(reply_, LV_OBJ_FLAG_HIDDEN);
    if (reply_timer_ != nullptr) lv_timer_pause(reply_timer_);
    reply_fresh_ = true;
}
