#include "wifi_board.h"
#include "display/lcd_display.h"
#include "esp_lcd_co5300.h"

#include "codecs/box_audio_codec.h"
#include "application.h"
#include "button.h"
#include "led/single_led.h"
#include "mcp_server.h"
#include "config.h"
#include "power_save_timer.h"
#include "axp2101.h"
#include "i2c_device.h"

#include <esp_log.h>
#include <esp_lcd_panel_vendor.h>
#include <driver/i2c_master.h>
#include <driver/spi_master.h>
#include "esp_io_expander_tca9554.h"
#include "settings.h"

#include <esp_lcd_touch_cst9217.h>
#if CONFIG_BOARD_TYPE_WAVESHARE_ESP32_S3_TOUCH_AMOLED_1_75C
#include "beomgo_ui.h"
#include "lvgl_theme.h"
#endif
#include <esp_lvgl_port.h>
#include <lvgl.h>
#include <esp_timer.h>
#include <cJSON.h>
#include <ctime>
#include <mutex>
#include <vector>
#include "assets/lang_config.h"

#if CONFIG_BOARD_TYPE_WAVESHARE_ESP32_S3_TOUCH_AMOLED_1_75C
// beomgo: 기기 자체 알람 (2026-12-13)
// 서버(NAS)가 알람을 맞추거나 범고가 서버에 붙을 때마다 "앞으로 울릴 시각 목록"을 통째로 보내 준다
// (MCP 도구 self.beomgo.set_alarms, 사용자 전용이라 AI 에게는 안 보임).
// 범고는 자기 시계로 기다렸다가 그 시각에 소리를 내고, 서버에 "[beomgo_alarm] 문장" 을 보내 범고 목소리로 말하게 한다.
// 서버 연결이 끊겨 있어도 기기에서 소리는 난다. 시각은 서버가 OTA 로 맞춰 준 한국 시간(UTC+9 를 그대로 epoch 로 씀).
class BeomgoAlarms {
public:
    static BeomgoAlarms& Get() { static BeomgoAlarms a; return a; }

    void Start() {
        Load();
        esp_timer_create_args_t args = {};
        args.callback = [](void*) { BeomgoAlarms::Get().Check(); };
        args.name = "beomgo_alarm";
        esp_timer_create(&args, &timer_);
        esp_timer_start_periodic(timer_, 5 * 1000 * 1000);
    }

    // [{"at": 1797150600, "text": "아침 먹을 시간이에요"}, ...] → 저장한 개수, 틀리면 -1
    int Replace(const std::string& json) {
        cJSON* root = cJSON_Parse(json.c_str());
        if (!cJSON_IsArray(root)) { cJSON_Delete(root); return -1; }
        std::vector<Item> items;
        cJSON* it = nullptr;
        cJSON_ArrayForEach(it, root) {
            cJSON* at = cJSON_GetObjectItem(it, "at");
            cJSON* text = cJSON_GetObjectItem(it, "text");
            if (cJSON_IsNumber(at) && cJSON_IsString(text) && items.size() < kMax) {
                items.push_back({(int64_t)at->valuedouble, text->valuestring});
            }
        }
        cJSON_Delete(root);
        std::lock_guard<std::mutex> lock(mutex_);
        items_ = std::move(items);
        Save();
        ESP_LOGI("BeomgoAlarm", "alarms replaced: %d", (int)items_.size());
        return (int)items_.size();
    }

private:
    struct Item { int64_t at; std::string text; };
    static constexpr size_t kMax = 40;
    static constexpr int64_t kLate = 15 * 60;   // 15분 넘게 지난 건 안 울린다 (꺼져 있다 켜진 경우)
    std::mutex mutex_;
    std::vector<Item> items_;
    esp_timer_handle_t timer_ = nullptr;

    void Load() {
        Settings st("beomgo_alarm");
        std::string json = st.GetString("list", "[]");
        Replace(json);
    }
    void Save() {  // mutex_ 잡은 채로 부른다
        cJSON* arr = cJSON_CreateArray();
        for (auto& i : items_) {
            cJSON* o = cJSON_CreateObject();
            cJSON_AddNumberToObject(o, "at", (double)i.at);
            cJSON_AddStringToObject(o, "text", i.text.c_str());
            cJSON_AddItemToArray(arr, o);
        }
        char* out = cJSON_PrintUnformatted(arr);
        Settings st("beomgo_alarm", true);
        st.SetString("list", out ? out : "[]");
        cJSON_free(out);
        cJSON_Delete(arr);
    }

    void Check() {
        int64_t now = (int64_t)time(nullptr);
        if (now < 1700000000) return;  // 아직 시계가 안 맞음
        std::vector<Item> due;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            std::vector<Item> keep;
            for (auto& i : items_) (i.at <= now ? due : keep).push_back(i);
            if (due.empty()) return;
            items_ = std::move(keep);
            Save();
        }
        for (auto& i : due) {
            if (now - i.at > kLate) continue;
            Ring(i.text);
            break;  // 같은 때 여러 개면 하나만 (서버가 나머지도 말해 준다)
        }
    }

    // 알람 울리기 (2026-12-13 파비포: 진동 대신 맑은 딩동댕동, 30초쯤 울리고 저절로 꺼짐)
    // 1) 대화 중이면 그 대화를 먼저 끝낸다  2) 딩동댕동 동댕딩동을 30초 동안 되풀이
    //    (그 사이 "Hi ESP"·버튼·화면으로 범고를 깨우면 바로 멈춤)  3) 서버에 붙어 범고 목소리로 알람 문장
    //    서버에 못 붙어도 소리는 이미 났다.
    static constexpr int kChimeEveryMs = 5800;   // 한 소절 5.4초 + 쉼
    static constexpr int kRingMs = 30 * 1000;
    static inline std::string pending_;
    static inline int elapsed_ms_ = 0;
    static inline int chimes_ = 0;
    static inline int tries_ = 0;
    static inline esp_timer_handle_t chime_timer_ = nullptr;
    static inline esp_timer_handle_t speak_timer_ = nullptr;

    static bool Idle() { return Application::GetInstance().GetDeviceState() == kDeviceStateIdle; }

    static void Ring(const std::string& text) {
        ESP_LOGI("BeomgoAlarm", "ring: %s", text.c_str());
        auto& app = Application::GetInstance();
        app.Schedule([]() {
            auto display = Board::GetInstance().GetDisplay();
            display->SetPowerSaveMode(false);
            display->SetEmotion("surprised");
        });
        pending_ = "[beomgo_alarm]" + text;
        elapsed_ms_ = 0;
        chimes_ = 0;
        tries_ = 0;
        if (chime_timer_ == nullptr) {
            esp_timer_create_args_t args = {};
            args.callback = [](void*) { ChimeTick(); };
            args.name = "beomgo_chime";
            esp_timer_create(&args, &chime_timer_);
            esp_timer_create_args_t sargs = {};
            sargs.callback = [](void*) { SpeakTick(); };
            sargs.name = "beomgo_speak";
            esp_timer_create(&sargs, &speak_timer_);
        }
        esp_timer_stop(chime_timer_);
        esp_timer_stop(speak_timer_);
        if (!Idle()) app.WakeWordInvoke(pending_);  // 듣기 중이면 닫고, 말하는 중이면 멈춤 (대기면 안 부름)
        esp_timer_start_once(chime_timer_, 300 * 1000);
    }

    static void ChimeTick() {
        auto& app = Application::GetInstance();
        if (chimes_ == 0 && !Idle()) {          // 하던 대화가 아직 안 끝남 → 조금 더 기다림 (최대 6초)
            elapsed_ms_ += 1000;
            if (elapsed_ms_ < 6000) {
                app.WakeWordInvoke(pending_);
                esp_timer_start_once(chime_timer_, 1000 * 1000);
                return;
            }
        }
        if (chimes_ > 0 && !Idle()) {           // 울리는 중에 사람이 범고를 깨움 → 그만 울리고 바로 말하기
            ESP_LOGI("BeomgoAlarm", "stopped by user after %d chimes", chimes_);
            esp_timer_start_once(speak_timer_, 500 * 1000);
            return;
        }
        if (chimes_ > 0 && elapsed_ms_ >= kRingMs) {
            esp_timer_start_once(speak_timer_, 300 * 1000);
            return;
        }
        app.PlaySound(Lang::Sounds::OGG_BEOMGO_CHIME);
        chimes_++;
        elapsed_ms_ += kChimeEveryMs;
        esp_timer_start_once(chime_timer_, kChimeEveryMs * 1000);
    }

    // 대기 상태면 서버에 붙어 말함. 대화 중이면 WakeWordInvoke 가 그 대화를 끝내기만 하므로 1.5초 뒤 다시
    // (2026-12-13 실기기: 듣는 중에 울려서 말 없이 idle 로만 감)
    static void SpeakTick() {
        bool idle = Idle();
        Application::GetInstance().WakeWordInvoke(pending_);
        if (!idle && ++tries_ < 6) {
            esp_timer_start_once(speak_timer_, 1500 * 1000);
        }
    }
};
#endif

#define TAG "WaveshareEsp32s3TouchAMOLED1inch75"

class Pmic : public Axp2101 {
public:
    Pmic(i2c_master_bus_handle_t i2c_bus, uint8_t addr) : Axp2101(i2c_bus, addr) {
        WriteReg(0x22, 0b110); // PWRON > OFFLEVEL as POWEROFF Source enable
        WriteReg(0x27, 0x10);  // hold 4s to power off

        // Disable All DCs but DC1
        WriteReg(0x80, 0x01);
        // Disable All LDOs
        WriteReg(0x90, 0x00);
        WriteReg(0x91, 0x00);

        // Set DC1 to 3.3V
        WriteReg(0x82, (3300 - 1500) / 100);

        // Set ALDO1 to 3.3V
        WriteReg(0x92, (3300 - 500) / 100);

        // Enable ALDO1(MIC)
        WriteReg(0x90, 0x01);

        WriteReg(0x64, 0x02); // CV charger voltage setting to 4.1V

        WriteReg(0x61, 0x02); // set Main battery precharge current to 50mA
        WriteReg(0x62, 0x08); // set Main battery charger current to 400mA ( 0x08-200mA, 0x09-300mA, 0x0A-400mA )
        WriteReg(0x63, 0x01); // set Main battery term charge current to 25mA
    }
};

#define LCD_OPCODE_WRITE_CMD (0x02ULL)
#define LCD_OPCODE_READ_CMD (0x03ULL)
#define LCD_OPCODE_WRITE_COLOR (0x32ULL)

static const co5300_lcd_init_cmd_t vendor_specific_init[] = {
    // set display to qspi mode
    {0xFE, (uint8_t[]){0x20}, 1, 0},
    {0x19, (uint8_t[]){0x10}, 1, 0},
    {0x1C, (uint8_t[]){0xA0}, 1, 0},

    {0xFE, (uint8_t[]){0x00}, 1, 0},
    {0xC4, (uint8_t[]){0x80}, 1, 0},
    {0x3A, (uint8_t[]){0x55}, 1, 0},
    {0x35, (uint8_t[]){0x00}, 1, 0},
    {0x53, (uint8_t[]){0x20}, 1, 0},
    {0x51, (uint8_t[]){0xFF}, 1, 0},
    {0x63, (uint8_t[]){0xFF}, 1, 0},
    {0x2A, (uint8_t[]){0x00, 0x06, 0x01, 0xD7}, 4, 0},
    {0x2B, (uint8_t[]){0x00, 0x00, 0x01, 0xD1}, 4, 600},
    {0x11, NULL, 0, 600},
    {0x29, NULL, 0, 0},
};

// 在waveshare_amoled_1_75类之前添加新的显示类
class CustomLcdDisplay : public SpiLcdDisplay {
public:
    static void rounder_event_cb(lv_event_t* e) {
        lv_area_t* area = (lv_area_t* )lv_event_get_param(e);
        uint16_t x1 = area->x1;
        uint16_t x2 = area->x2;

        uint16_t y1 = area->y1;
        uint16_t y2 = area->y2;

        // round the start of coordinate down to the nearest 2M number
        area->x1 = (x1 >> 1) << 1;
        area->y1 = (y1 >> 1) << 1;
        // round the end of coordinate up to the nearest 2N+1 number
        area->x2 = ((x2 >> 1) << 1) + 1;
        area->y2 = ((y2 >> 1) << 1) + 1;
    }

    CustomLcdDisplay(esp_lcd_panel_io_handle_t io_handle,
                     esp_lcd_panel_handle_t panel_handle,
                     int width,
                     int height,
                     int offset_x,
                     int offset_y,
                     bool mirror_x,
                     bool mirror_y,
                     bool swap_xy)
        : SpiLcdDisplay(io_handle, panel_handle,
                        width, height, offset_x, offset_y, mirror_x, mirror_y, swap_xy) {
        // Note: UI customization should be done in SetupUI(), not in constructor
        // to ensure lvgl objects are created before accessing them
    }

    virtual void SetupUI() override {
        // Call parent SetupUI() first to create all lvgl objects
        SpiLcdDisplay::SetupUI();

        DisplayLockGuard lock(this);
        lv_obj_set_style_pad_left(status_bar_, LV_HOR_RES*  0.1, 0);
        lv_obj_set_style_pad_right(status_bar_, LV_HOR_RES*  0.1, 0);
        lv_display_add_event_cb(display_, rounder_event_cb, LV_EVENT_INVALIDATE_AREA, NULL);
#if CONFIG_BOARD_TYPE_WAVESHARE_ESP32_S3_TOUCH_AMOLED_1_75C
        // beomgo: 화면은 범고 얼굴만. 범고가 한 말 자막은 끈다 (2026-12-12 파비포)
        hide_subtitle_ = true;
        if (bottom_bar_ != nullptr) lv_obj_add_flag(bottom_bar_, LV_OBJ_FLAG_HIDDEN);
        // beomgo Phase 3: 숨은 버튼(키패드·빠른 입력·말하기) + 키패드 화면 (HANDOFF 7·8장)
        auto lvgl_theme = static_cast<LvglTheme*>(current_theme_);
        BeomgoUi::GetInstance().Setup(lvgl_theme->text_font(), lvgl_theme->icon_font());
        BeomgoUi::GetInstance().OnFaceCovered([this](bool covered) { SetFaceCovered(covered); });
#endif
    }

#if CONFIG_BOARD_TYPE_WAVESHARE_ESP32_S3_TOUCH_AMOLED_1_75C
    // beomgo: 키패드가 얼굴을 가리는 동안 얼굴 GIF 를 멈추고 숨긴다 (LVGL 잠금 안에서 불림)
    bool face_covered_ = false;
    void SetFaceCovered(bool covered) {
        if (covered == face_covered_) return;
        face_covered_ = covered;
        ESP_LOGI(TAG, "beomgo face %s", covered ? "covered (gif paused)" : "visible");
        if (gif_controller_) {
            if (covered) gif_controller_->Pause(); else gif_controller_->Resume();
        }
        if (emoji_box_ != nullptr) {
            if (covered) lv_obj_add_flag(emoji_box_, LV_OBJ_FLAG_HIDDEN);
            else lv_obj_remove_flag(emoji_box_, LV_OBJ_FLAG_HIDDEN);
        }
    }

    // 표정이 바뀌면 GIF 가 새로 만들어져 다시 돈다 → 가려진 동안은 바로 멈춘다
    virtual bool SetEmotion(const char* emotion) override {
        bool shown = SpiLcdDisplay::SetEmotion(emotion);
        DisplayLockGuard lock(this);
        if (face_covered_ && gif_controller_) gif_controller_->Pause();
        return shown;
    }
#endif

#if CONFIG_BOARD_TYPE_WAVESHARE_ESP32_S3_TOUCH_AMOLED_1_75C
    // beomgo: 키패드·빠른 입력으로 물은 것의 대답은 말풍선 글자로 (HANDOFF 9장)
    virtual void SetChatMessage(const char* role, const char* content) override {
        SpiLcdDisplay::SetChatMessage(role, content);
        bool text_mode = Application::GetInstance().IsTextReplyMode();
        if (strcmp(role, "assistant") == 0) ESP_LOGI(TAG, "assistant text (text mode %d)", (int)text_mode);
        if (strcmp(role, "assistant") == 0 && text_mode) {
            DisplayLockGuard lock(this);
            BeomgoUi::GetInstance().AppendReply(content);
        }
    }
#endif
};

class CustomBacklight : public Backlight {
public:
    CustomBacklight(esp_lcd_panel_io_handle_t panel_io) : Backlight(), panel_io_(panel_io) {}

protected:
    esp_lcd_panel_io_handle_t panel_io_;

    virtual void SetBrightnessImpl(uint8_t brightness) override {
        auto display = Board::GetInstance().GetDisplay();
        DisplayLockGuard lock(display);
        uint8_t data[1] = {((uint8_t)((255*  brightness) / 100))};
        int lcd_cmd = 0x51;
        lcd_cmd &= 0xff;
        lcd_cmd <<= 8;
        lcd_cmd |= LCD_OPCODE_WRITE_CMD << 24;
        esp_lcd_panel_io_tx_param(panel_io_, lcd_cmd, &data, sizeof(data));
    }
};

class WaveshareEsp32s3TouchAMOLED1inch75 : public WifiBoard {
private:
    i2c_master_bus_handle_t i2c_bus_;
    Pmic* pmic_ = nullptr;
    Button boot_button_;
    CustomLcdDisplay* display_;
    CustomBacklight* backlight_;
    esp_io_expander_handle_t io_expander = NULL;
    PowerSaveTimer* power_save_timer_;

    void InitializePowerSaveTimer() {
#if CONFIG_BOARD_TYPE_WAVESHARE_ESP32_S3_TOUCH_AMOLED_1_75C
        // beomgo: 배터리일 때 5분 뒤 전원이 꺼지면 알람을 못 울린다 → 자동 꺼짐 안 함 (화면만 어두워짐)
        power_save_timer_ = new PowerSaveTimer(-1, 60, -1);
#else
        power_save_timer_ = new PowerSaveTimer(-1, 60, 300);
#endif
        power_save_timer_->OnEnterSleepMode([this]() {
            GetDisplay()->SetPowerSaveMode(true);
            GetBacklight()->SetBrightness(20); });
        power_save_timer_->OnExitSleepMode([this]() {
            GetDisplay()->SetPowerSaveMode(false);
            GetBacklight()->RestoreBrightness(); });
        power_save_timer_->OnShutdownRequest([this](){ 
            pmic_->PowerOff(); });
        power_save_timer_->SetEnabled(true);
    }

    void InitializeCodecI2c() {
        // Initialize I2C peripheral
        i2c_master_bus_config_t i2c_bus_cfg = {
            .i2c_port = I2C_NUM_0,
            .sda_io_num = AUDIO_CODEC_I2C_SDA_PIN,
            .scl_io_num = AUDIO_CODEC_I2C_SCL_PIN,
            .clk_source = I2C_CLK_SRC_DEFAULT,
            .flags = {
                .enable_internal_pullup = 1,
            },
        };
        ESP_ERROR_CHECK(i2c_new_master_bus(&i2c_bus_cfg, &i2c_bus_));
    }

    void InitializeTca9554(void) {
        esp_err_t ret = esp_io_expander_new_i2c_tca9554(i2c_bus_, I2C_ADDRESS, &io_expander);
        if (ret != ESP_OK)
            ESP_LOGE(TAG, "TCA9554 create returned error");
        ret = esp_io_expander_set_dir(io_expander, IO_EXPANDER_PIN_NUM_4, IO_EXPANDER_INPUT);
        ESP_ERROR_CHECK(ret);
    }

    void InitializeAxp2101() {
        ESP_LOGI(TAG, "Init AXP2101");
        pmic_ = new Pmic(i2c_bus_, 0x34);
    }

    void InitializeSpi() {
        spi_bus_config_t buscfg = {};
        buscfg.sclk_io_num = EXAMPLE_PIN_NUM_LCD_PCLK;
        buscfg.data0_io_num = EXAMPLE_PIN_NUM_LCD_DATA0;
        buscfg.data1_io_num = EXAMPLE_PIN_NUM_LCD_DATA1;
        buscfg.data2_io_num = EXAMPLE_PIN_NUM_LCD_DATA2;
        buscfg.data3_io_num = EXAMPLE_PIN_NUM_LCD_DATA3;
        buscfg.max_transfer_sz = DISPLAY_WIDTH*  DISPLAY_HEIGHT*  sizeof(uint16_t);
        buscfg.flags = SPICOMMON_BUSFLAG_QUAD;
        ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &buscfg, SPI_DMA_CH_AUTO));
    }

    void InitializeButtons() {
        boot_button_.OnClick([this]() {
            auto& app = Application::GetInstance();
            if (app.GetDeviceState() == kDeviceStateStarting) {
                EnterWifiConfigMode();
                return;
            }
            app.ToggleChatState();
        });

#if CONFIG_USE_DEVICE_AEC
        boot_button_.OnDoubleClick([this]() {
            auto& app = Application::GetInstance();
            if (app.GetDeviceState() == kDeviceStateIdle) {
                app.SetAecMode(app.GetAecMode() == kAecOff ? kAecOnDeviceSide : kAecOff);
            }
        });
#endif
    }

    void InitializeDisplay() {
        esp_lcd_panel_io_handle_t panel_io = nullptr;
        esp_lcd_panel_handle_t panel = nullptr;

        // 液晶屏控制IO初始化
        ESP_LOGD(TAG, "Install panel IO");
        esp_lcd_panel_io_spi_config_t io_config = {};
        io_config.cs_gpio_num = EXAMPLE_PIN_NUM_LCD_CS;
        io_config.dc_gpio_num = GPIO_NUM_NC;
        io_config.spi_mode = 0;
        io_config.pclk_hz = 40 * 1000 * 1000;
        io_config.trans_queue_depth = 10;
        io_config.lcd_cmd_bits = 32;
        io_config.lcd_param_bits = 8;
        io_config.flags.quad_mode = true;
        ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(SPI2_HOST, &io_config, &panel_io));

        // 初始化液晶屏驱动芯片
        ESP_LOGD(TAG, "Install LCD driver");
        const co5300_vendor_config_t vendor_config = {
            .init_cmds = &vendor_specific_init[0],
            .init_cmds_size = sizeof(vendor_specific_init) / sizeof(co5300_lcd_init_cmd_t),
            .flags = {
                .use_qspi_interface = 1,
            }};

        esp_lcd_panel_dev_config_t panel_config = {};
        panel_config.reset_gpio_num = EXAMPLE_PIN_NUM_LCD_RST;
        panel_config.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB;
        panel_config.bits_per_pixel = 16;
        panel_config.vendor_config = (void* )&vendor_config;
        ESP_ERROR_CHECK(esp_lcd_new_panel_co5300(panel_io, &panel_config, &panel));
        esp_lcd_panel_set_gap(panel, 0x06, 0);
        esp_lcd_panel_reset(panel);
        esp_lcd_panel_init(panel);
        esp_lcd_panel_invert_color(panel, false);
        esp_lcd_panel_mirror(panel, DISPLAY_MIRROR_X, DISPLAY_MIRROR_Y);
        esp_lcd_panel_disp_on_off(panel, true);
        display_ = new CustomLcdDisplay(panel_io, panel,
                                        DISPLAY_WIDTH, DISPLAY_HEIGHT, DISPLAY_OFFSET_X, DISPLAY_OFFSET_Y, DISPLAY_MIRROR_X, DISPLAY_MIRROR_Y, DISPLAY_SWAP_XY);
        backlight_ = new CustomBacklight(panel_io);
        backlight_->RestoreBrightness();
    }

    void InitializeTouch() {
        esp_lcd_touch_handle_t tp;
        esp_lcd_touch_config_t tp_cfg = {
            .x_max = DISPLAY_WIDTH - 1,
            .y_max = DISPLAY_HEIGHT - 1,
            .rst_gpio_num = PIN_NUM_TOUCH_RST,
            .int_gpio_num = PIN_NUM_TOUCH_INT,
            .levels = {
                .reset = 0,
                .interrupt = 0,
            },
            .flags = {
                .swap_xy = 0,
                .mirror_x = 1,
                .mirror_y = 1,
            },
        };
        esp_lcd_panel_io_handle_t tp_io_handle = NULL;
        esp_lcd_panel_io_i2c_config_t tp_io_config = ESP_LCD_TOUCH_IO_I2C_CST9217_CONFIG();
        tp_io_config.scl_speed_hz = 400*  1000;
        ESP_ERROR_CHECK(esp_lcd_new_panel_io_i2c(i2c_bus_, &tp_io_config, &tp_io_handle));
        ESP_LOGI(TAG, "Initialize touch controller");
        ESP_ERROR_CHECK(esp_lcd_touch_new_i2c_cst9217(tp_io_handle, &tp_cfg, &tp));
        const lvgl_port_touch_cfg_t touch_cfg = {
            .disp = lv_display_get_default(),
            .handle = tp,
        };
        lvgl_port_add_touch(&touch_cfg);
        ESP_LOGI(TAG, "Touch panel initialized successfully");
    }

    // 初始化工具
    void InitializeTools() {
        auto &mcp_server = McpServer::GetInstance();
        mcp_server.AddTool("self.system.reconfigure_wifi",
            "End this conversation and enter WiFi configuration mode.\n"
            "**CAUTION** You must ask the user to confirm this action.",
            PropertyList(), [this](const PropertyList& properties) {
                EnterWifiConfigMode();
                return true;
            });
#if CONFIG_BOARD_TYPE_WAVESHARE_ESP32_S3_TOUCH_AMOLED_1_75C
        mcp_server.AddUserOnlyTool("self.beomgo.set_alarms",
            "Replace the device's own alarm list. alarms = JSON array of {at: local epoch seconds, text}.",
            PropertyList({Property("alarms", kPropertyTypeString)}),
            [](const PropertyList& properties) -> ToolResult {
                int n = BeomgoAlarms::Get().Replace(properties["alarms"].value<std::string>());
                if (n < 0) return std::unexpected(std::string("alarms must be a JSON array"));
                return n;
            });
        BeomgoAlarms::Get().Start();
#endif
    }

public:
    WaveshareEsp32s3TouchAMOLED1inch75() : boot_button_(BOOT_BUTTON_GPIO) {
        InitializePowerSaveTimer();
        InitializeCodecI2c();
#if CONFIG_BOARD_TYPE_WAVESHARE_ESP32_S3_TOUCH_AMOLED_1_75
        InitializeTca9554();
#endif
        InitializeAxp2101();
        InitializeSpi();
        InitializeDisplay();
        InitializeTouch();
        InitializeButtons();
        InitializeTools();
    }

    virtual AudioCodec* GetAudioCodec() override {
        static BoxAudioCodec audio_codec(
            i2c_bus_, 
            AUDIO_INPUT_SAMPLE_RATE, 
            AUDIO_OUTPUT_SAMPLE_RATE,
            AUDIO_I2S_GPIO_MCLK, 
            AUDIO_I2S_GPIO_BCLK, 
            AUDIO_I2S_GPIO_WS, 
            AUDIO_I2S_GPIO_DOUT, 
            AUDIO_I2S_GPIO_DIN,
            AUDIO_CODEC_PA_PIN, 
            AUDIO_CODEC_ES8311_ADDR, 
            AUDIO_CODEC_ES7210_ADDR, 
            AUDIO_INPUT_REFERENCE);
        return &audio_codec;
    }

    virtual Display* GetDisplay() override {
        return display_;
    }

    virtual Backlight* GetBacklight() override {
        return backlight_;
    }

    virtual bool GetBatteryLevel(int &level, bool &charging, bool &discharging) override {
        static bool last_discharging = false;
        charging = pmic_->IsCharging();
        discharging = pmic_->IsDischarging();
        if (discharging != last_discharging)
        {
            power_save_timer_->SetEnabled(discharging);
            last_discharging = discharging;
        }

        level = pmic_->GetBatteryLevel();
        return true;
    }

    virtual void SetPowerSaveLevel(PowerSaveLevel level) override {
        if (level != PowerSaveLevel::LOW_POWER) {
            power_save_timer_->WakeUp();
        }
        WifiBoard::SetPowerSaveLevel(level);
    }
};

DECLARE_BOARD(WaveshareEsp32s3TouchAMOLED1inch75);
