#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_err.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_ldo_regulator.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_lcd_ek79007.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lvgl_port.h"
#include "jpeg_decoder.h"
#include "lvgl.h"
#include "nvs_flash.h"

#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"

#define DISPLAY_WIDTH 1024
#define DISPLAY_HEIGHT 600
#define DISPLAY_BYTES_PER_PIXEL 2
#define JPEG_MAX_SIZE (2 * 1024 * 1024)
#define JPEG_INITIAL_CAPACITY (64 * 1024)
#define LCD_BACKLIGHT_GPIO GPIO_NUM_31
#define LCD_BACKLIGHT_PWM_HZ 30000
#define WIFI_CONNECTED_BIT BIT0

static const char *TAG = "immich-frame";

typedef struct {
    uint8_t *data;
    size_t length;
    size_t capacity;
    bool overflow;
} jpeg_frame_t;

static EventGroupHandle_t s_wifi_events;
static lv_obj_t *s_frame_image;
static lv_obj_t *s_status_label;
static lv_image_dsc_t s_image_descriptor;
static uint8_t *s_current_pixels;
static uint8_t *s_previous_pixels;
static esp_ldo_channel_handle_t s_lcd_io_ldo;
static esp_ldo_channel_handle_t s_lcd_analog_ldo;
static esp_lcd_dsi_bus_handle_t s_dsi_bus;
static esp_lcd_panel_io_handle_t s_dbi_io;
static esp_lcd_panel_handle_t s_lcd_panel;

static esp_err_t set_backlight(uint32_t brightness)
{
    if (brightness > 100) {
        return ESP_ERR_INVALID_ARG;
    }

    uint32_t duty = brightness == 0 ? 0 : brightness * 18 + 200;
    esp_err_t err = ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, duty);
    if (err != ESP_OK) {
        return err;
    }
    return ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

static esp_err_t init_backlight(void)
{
    const gpio_config_t backlight_gpio_config = {
        .pin_bit_mask = 1ULL << LCD_BACKLIGHT_GPIO,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = false,
        .pull_down_en = false,
        .intr_type = GPIO_INTR_DISABLE,
    };
    esp_err_t err = gpio_config(&backlight_gpio_config);
    if (err != ESP_OK) {
        return err;
    }

    const ledc_timer_config_t timer_config = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = LEDC_TIMER_11_BIT,
        .timer_num = LEDC_TIMER_0,
        .freq_hz = LCD_BACKLIGHT_PWM_HZ,
        .clk_cfg = LEDC_USE_PLL_DIV_CLK,
    };
    err = ledc_timer_config(&timer_config);
    if (err != ESP_OK) {
        return err;
    }

    const ledc_channel_config_t channel_config = {
        .gpio_num = LCD_BACKLIGHT_GPIO,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_0,
        .intr_type = LEDC_INTR_DISABLE,
        .timer_sel = LEDC_TIMER_0,
        .duty = 0,
        .hpoint = 0,
    };
    err = ledc_channel_config(&channel_config);
    if (err != ESP_OK) {
        return err;
    }
    return set_backlight(0);
}

static esp_err_t init_panel(void)
{
    const esp_ldo_channel_config_t io_ldo_config = {
        .chan_id = 3,
        .voltage_mv = 2500,
    };
    esp_err_t err = esp_ldo_acquire_channel(&io_ldo_config, &s_lcd_io_ldo);
    if (err != ESP_OK) {
        return err;
    }

    const esp_ldo_channel_config_t analog_ldo_config = {
        .chan_id = 4,
        .voltage_mv = 3300,
    };
    err = esp_ldo_acquire_channel(&analog_ldo_config, &s_lcd_analog_ldo);
    if (err != ESP_OK) {
        return err;
    }

    err = init_backlight();
    if (err != ESP_OK) {
        return err;
    }

    const esp_lcd_dsi_bus_config_t bus_config = {
        .bus_id = 0,
        .num_data_lanes = 2,
        .phy_clk_src = MIPI_DSI_PHY_CLK_SRC_DEFAULT,
        .lane_bit_rate_mbps = 900,
    };
    err = esp_lcd_new_dsi_bus(&bus_config, &s_dsi_bus);
    if (err != ESP_OK) {
        return err;
    }

    const esp_lcd_dbi_io_config_t dbi_config = {
        .virtual_channel = 0,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
    };
    err = esp_lcd_new_panel_io_dbi(s_dsi_bus, &dbi_config, &s_dbi_io);
    if (err != ESP_OK) {
        return err;
    }

    const esp_lcd_dpi_panel_config_t dpi_config = {
        .dpi_clk_src = MIPI_DSI_DPI_CLK_SRC_DEFAULT,
        .dpi_clock_freq_mhz = 51,
        .virtual_channel = 0,
        .pixel_format = LCD_COLOR_PIXEL_FORMAT_RGB565,
        .num_fbs = 2,
        .video_timing = {
            .h_size = DISPLAY_WIDTH,
            .v_size = DISPLAY_HEIGHT,
            .hsync_back_porch = 160,
            .hsync_pulse_width = 70,
            .hsync_front_porch = 160,
            .vsync_back_porch = 23,
            .vsync_pulse_width = 10,
            .vsync_front_porch = 12,
        },
        .flags.use_dma2d = true,
    };
    const ek79007_vendor_config_t vendor_config = {
        .mipi_config = {
            .dsi_bus = s_dsi_bus,
            .dpi_config = &dpi_config,
        },
    };
    const esp_lcd_panel_dev_config_t panel_config = {
        .reset_gpio_num = -1,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
        .vendor_config = (void *)&vendor_config,
    };
    err = esp_lcd_new_panel_ek79007(s_dbi_io, &panel_config, &s_lcd_panel);
    if (err != ESP_OK) {
        return err;
    }
    err = esp_lcd_panel_reset(s_lcd_panel);
    if (err != ESP_OK) {
        return err;
    }
    return esp_lcd_panel_init(s_lcd_panel);
}

static esp_err_t init_display(void)
{
    esp_err_t err = init_panel();
    if (err != ESP_OK) {
        return err;
    }

    const lvgl_port_cfg_t lvgl_config = {
        .task_priority = configMAX_PRIORITIES - 4,
        .task_stack = 8192 * 2,
        .task_affinity = -1,
        .task_max_sleep_ms = 10,
        .timer_period_ms = 5,
    };
    err = lvgl_port_init(&lvgl_config);
    if (err != ESP_OK) {
        return err;
    }

    const lvgl_port_display_cfg_t display_config = {
        .io_handle = s_dbi_io,
        .panel_handle = s_lcd_panel,
        .control_handle = s_lcd_panel,
        .buffer_size = DISPLAY_WIDTH * DISPLAY_HEIGHT,
        .double_buffer = true,
        .hres = DISPLAY_WIDTH,
        .vres = DISPLAY_HEIGHT,
        .monochrome = false,
        .color_format = LV_COLOR_FORMAT_RGB565,
        .rotation = {
            .swap_xy = false,
            .mirror_x = false,
            .mirror_y = false,
        },
        .flags = {
            .buff_dma = false,
            .buff_spiram = true,
            .sw_rotate = true,
            .swap_bytes = false,
            .direct_mode = true,
        },
    };
    const lvgl_port_display_dsi_cfg_t dsi_display_config = {
        .flags = {
            .avoid_tearing = true,
        },
    };
    lv_display_t *display = lvgl_port_add_disp_dsi(&display_config, &dsi_display_config);
    if (display == NULL) {
        return ESP_ERR_NO_MEM;
    }

    if (!lvgl_port_lock(0)) {
        return ESP_FAIL;
    }

    lv_obj_t *screen = lv_screen_active();
    lv_obj_set_style_bg_color(screen, lv_color_hex(0x000000), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, LV_PART_MAIN);
    s_frame_image = lv_image_create(screen);
    s_status_label = lv_label_create(screen);
    if (s_frame_image == NULL || s_status_label == NULL) {
        lvgl_port_unlock();
        return ESP_ERR_NO_MEM;
    }
    lv_obj_set_size(s_frame_image, DISPLAY_WIDTH, DISPLAY_HEIGHT);
    lv_obj_align(s_frame_image, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_label_set_text(s_status_label, "Waiting for image stream...");
    lv_obj_center(s_status_label);
    lvgl_port_unlock();

    return set_backlight(100);
}

static void set_status(const char *text)
{
    if (s_status_label == NULL || !lvgl_port_lock(0)) {
        return;
    }
    lv_label_set_text(s_status_label, text);
    lvgl_port_unlock();
}

static void wifi_event_handler(void *arg, esp_event_base_t event_base,
                               int32_t event_id, void *event_data)
{
    (void)arg;
    (void)event_data;

    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        esp_err_t err = esp_wifi_connect();
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "Wi-Fi connect request failed: %s", esp_err_to_name(err));
        }
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        xEventGroupClearBits(s_wifi_events, WIFI_CONNECTED_BIT);
        esp_err_t err = esp_wifi_connect();
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "Wi-Fi reconnect request failed: %s", esp_err_to_name(err));
        }
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *event = event_data;
        ESP_LOGI(TAG, "Connected to Wi-Fi; IP address: " IPSTR,
                 IP2STR(&event->ip_info.ip));
        xEventGroupSetBits(s_wifi_events, WIFI_CONNECTED_BIT);
    }
}

static esp_err_t init_wifi(void)
{
    const size_t ssid_length = strlen(CONFIG_IMMICH_WIFI_SSID);
    const size_t password_length = strlen(CONFIG_IMMICH_WIFI_PASSWORD);
    if (ssid_length == 0 || ssid_length > sizeof(((wifi_config_t *)0)->sta.ssid) ||
        password_length >= sizeof(((wifi_config_t *)0)->sta.password)) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        err = nvs_flash_erase();
        if (err != ESP_OK) {
            return err;
        }
        err = nvs_flash_init();
    }
    if (err != ESP_OK) {
        return err;
    }

    err = esp_netif_init();
    if (err != ESP_OK) {
        return err;
    }
    err = esp_event_loop_create_default();
    if (err != ESP_OK) {
        return err;
    }
    if (esp_netif_create_default_wifi_sta() == NULL) {
        return ESP_FAIL;
    }

    s_wifi_events = xEventGroupCreate();
    if (s_wifi_events == NULL) {
        return ESP_ERR_NO_MEM;
    }

    err = esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                     &wifi_event_handler, NULL);
    if (err != ESP_OK) {
        return err;
    }
    err = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                     &wifi_event_handler, NULL);
    if (err != ESP_OK) {
        return err;
    }

    const wifi_init_config_t wifi_init_config = WIFI_INIT_CONFIG_DEFAULT();
    err = esp_wifi_init(&wifi_init_config);
    if (err != ESP_OK) {
        return err;
    }

    wifi_config_t wifi_config = {0};
    memcpy(wifi_config.sta.ssid, CONFIG_IMMICH_WIFI_SSID, ssid_length);
    memcpy(wifi_config.sta.password, CONFIG_IMMICH_WIFI_PASSWORD, password_length);
    wifi_config.sta.pmf_cfg.capable = true;
    wifi_config.sta.pmf_cfg.required = false;
    wifi_config.sta.threshold.authmode = WIFI_AUTH_OPEN;

    err = esp_wifi_set_storage(WIFI_STORAGE_RAM);
    if (err != ESP_OK) {
        return err;
    }
    err = esp_wifi_set_mode(WIFI_MODE_STA);
    if (err != ESP_OK) {
        return err;
    }
    err = esp_wifi_set_config(WIFI_IF_STA, &wifi_config);
    if (err != ESP_OK) {
        return err;
    }
    return esp_wifi_start();
}

static esp_err_t append_jpeg_data(jpeg_frame_t *frame, const uint8_t *data,
                                  size_t data_length)
{
    if (data_length > JPEG_MAX_SIZE - frame->length) {
        frame->overflow = true;
        return ESP_ERR_INVALID_SIZE;
    }

    const size_t required = frame->length + data_length;
    if (required > frame->capacity) {
        size_t capacity = frame->capacity == 0 ? JPEG_INITIAL_CAPACITY : frame->capacity;
        while (capacity < required) {
            capacity *= 2;
        }
        if (capacity > JPEG_MAX_SIZE) {
            capacity = JPEG_MAX_SIZE;
        }
        uint8_t *resized = heap_caps_realloc(frame->data, capacity,
                                             MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (resized == NULL) {
            return ESP_ERR_NO_MEM;
        }
        frame->data = resized;
        frame->capacity = capacity;
    }

    memcpy(frame->data + frame->length, data, data_length);
    frame->length = required;
    return ESP_OK;
}

static esp_err_t http_event_handler(esp_http_client_event_t *event)
{
    if (event->event_id != HTTP_EVENT_ON_DATA || event->data_len <= 0) {
        return ESP_OK;
    }
    return append_jpeg_data(event->user_data, event->data,
                            (size_t)event->data_len);
}

static esp_err_t fetch_jpeg_frame(jpeg_frame_t *frame)
{
    const esp_http_client_config_t http_config = {
        .url = CONFIG_IMMICH_FRAME_URL,
        .event_handler = http_event_handler,
        .user_data = frame,
        .timeout_ms = 15000,
        .buffer_size = 8192,
    };
    esp_http_client_handle_t client = esp_http_client_init(&http_config);
    if (client == NULL) {
        return ESP_ERR_NO_MEM;
    }

    esp_err_t err = esp_http_client_perform(client);
    int status_code = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);

    if (frame->overflow) {
        ESP_LOGE(TAG, "JPEG response exceeded the %u-byte limit", JPEG_MAX_SIZE);
        return ESP_ERR_INVALID_SIZE;
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Image request failed: %s", esp_err_to_name(err));
        return err;
    }
    if (status_code != 200) {
        ESP_LOGW(TAG, "Image server returned HTTP %d", status_code);
        return ESP_FAIL;
    }
    if (frame->length == 0) {
        ESP_LOGW(TAG, "Image server returned an empty frame");
        return ESP_ERR_INVALID_SIZE;
    }
    return ESP_OK;
}

static esp_err_t decode_jpeg_frame(const jpeg_frame_t *frame, uint8_t **pixels,
                                   size_t *pixel_bytes)
{
    esp_jpeg_image_cfg_t jpeg_config = {
        .indata = frame->data,
        .indata_size = frame->length,
        .out_format = JPEG_IMAGE_FORMAT_RGB565,
        .out_scale = JPEG_IMAGE_SCALE_0,
    };
    esp_jpeg_image_output_t image_info = {0};
    esp_err_t err = esp_jpeg_get_image_info(&jpeg_config, &image_info);
    if (err != ESP_OK) {
        return err;
    }
    if (image_info.width != DISPLAY_WIDTH || image_info.height != DISPLAY_HEIGHT) {
        ESP_LOGE(TAG, "Expected %dx%d JPEG, received %ux%u",
                 DISPLAY_WIDTH, DISPLAY_HEIGHT, image_info.width, image_info.height);
        return ESP_ERR_INVALID_SIZE;
    }

    const size_t expected_bytes =
        (size_t)DISPLAY_WIDTH * DISPLAY_HEIGHT * DISPLAY_BYTES_PER_PIXEL;
    if (image_info.output_len != expected_bytes) {
        ESP_LOGE(TAG, "Unexpected decoded size: %u bytes", image_info.output_len);
        return ESP_ERR_INVALID_SIZE;
    }

    uint8_t *output = heap_caps_malloc(image_info.output_len,
                                       MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (output == NULL) {
        return ESP_ERR_NO_MEM;
    }

    jpeg_config.outbuf = output;
    jpeg_config.outbuf_size = image_info.output_len;
    err = esp_jpeg_decode(&jpeg_config, &image_info);
    if (err != ESP_OK) {
        heap_caps_free(output);
        return err;
    }

    *pixels = output;
    *pixel_bytes = image_info.output_len;
    return ESP_OK;
}

static esp_err_t display_frame(uint8_t *pixels, size_t pixel_bytes)
{
    if (!lvgl_port_lock(0)) {
        return ESP_FAIL;
    }

    s_image_descriptor = (lv_image_dsc_t) {
        .header = {
            .magic = LV_IMAGE_HEADER_MAGIC,
            .cf = LV_COLOR_FORMAT_RGB565,
            .w = DISPLAY_WIDTH,
            .h = DISPLAY_HEIGHT,
        },
        .data_size = pixel_bytes,
        .data = pixels,
    };
    lv_image_set_src(s_frame_image, &s_image_descriptor);
    lv_obj_add_flag(s_status_label, LV_OBJ_FLAG_HIDDEN);
    lvgl_port_unlock();

    if (s_previous_pixels != NULL) {
        heap_caps_free(s_previous_pixels);
    }
    s_previous_pixels = s_current_pixels;
    s_current_pixels = pixels;
    return ESP_OK;
}

void app_main(void)
{
    ESP_ERROR_CHECK(init_display());
    ESP_LOGI(TAG, "CrowPanel DHE04310D display initialized at %dx%d",
             DISPLAY_WIDTH, DISPLAY_HEIGHT);

    if (CONFIG_IMMICH_WIFI_SSID[0] == '\0') {
        ESP_LOGE(TAG, "Set the Wi-Fi SSID and password in Project Configuration");
        set_status("Configure Wi-Fi in menuconfig");
        return;
    }
    if (CONFIG_IMMICH_FRAME_URL[0] == '\0') {
        ESP_LOGE(TAG, "Set the image URL in Project Configuration");
        set_status("Configure the image URL in menuconfig");
        return;
    }

    ESP_ERROR_CHECK(init_wifi());
    ESP_LOGI(TAG, "Requesting frames from %s", CONFIG_IMMICH_FRAME_URL);

    while (true) {
        xEventGroupWaitBits(s_wifi_events, WIFI_CONNECTED_BIT, pdFALSE, pdTRUE,
                            portMAX_DELAY);

        jpeg_frame_t frame = {0};
        esp_err_t err = fetch_jpeg_frame(&frame);
        if (err == ESP_OK) {
            uint8_t *pixels = NULL;
            size_t pixel_bytes = 0;
            err = decode_jpeg_frame(&frame, &pixels, &pixel_bytes);
            if (err == ESP_OK) {
                err = display_frame(pixels, pixel_bytes);
                if (err != ESP_OK) {
                    heap_caps_free(pixels);
                } else {
                    ESP_LOGI(TAG, "Displayed latest image frame");
                }
            }
            if (err != ESP_OK) {
                ESP_LOGW(TAG, "Frame decode/display failed: %s", esp_err_to_name(err));
            }
        }
        heap_caps_free(frame.data);
        vTaskDelay(pdMS_TO_TICKS(CONFIG_IMMICH_REFRESH_INTERVAL_MS));
    }
}
