#define _DEFAULT_SOURCE
#include "lvgl.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/gpio.h>
#include <linux/i2c.h>
#include <linux/i2c-dev.h>
#include <linux/spi/spidev.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

/* ---------------- hardware ---------------- */
#define LCD_W 320
#define LCD_H 480

#define GPIO_DC   140   /* PE12 / pin29 */
#define GPIO_RST  141   /* PE13 / pin31 */
#define GPIO_BLK  99    /* PD3  / pin33 */
#define GPIO_TRST 32    /* PB0  / pin11 */
#define GPIO_TINT 33    /* PB1  / pin13 */

static int chip_fd = -1;
static int dc_fd = -1, rst_fd = -1, blk_fd = -1, trst_fd = -1, tint_fd = -1;
static int spi_fd = -1;
static int i2c_fd = -1;

static int gpio_request(int offset, int output, int initial)
{
    struct gpiohandle_request req;
    memset(&req, 0, sizeof(req));
    req.lineoffsets[0] = offset;
    req.lines = 1;
    req.flags = output ? GPIOHANDLE_REQUEST_OUTPUT : GPIOHANDLE_REQUEST_INPUT;
    if(output) req.default_values[0] = initial ? 1 : 0;
    snprintf(req.consumer_label, sizeof(req.consumer_label), "lvgl-home");

    int ret = ioctl(chip_fd, GPIO_GET_LINEHANDLE_IOCTL, &req);
    if(ret < 0) {
        fprintf(stderr, "gpio %d request failed: %s\n", offset, strerror(errno));
        return -1;
    }
    return req.fd;
}

static void gpio_set(int fd, int value)
{
    if(fd < 0) return;
    struct gpiohandle_data data;
    memset(&data, 0, sizeof(data));
    data.values[0] = value ? 1 : 0;
    ioctl(fd, GPIOHANDLE_SET_LINE_VALUES_IOCTL, &data);
}

static int gpio_get(int fd)
{
    if(fd < 0) return 0;
    struct gpiohandle_data data;
    memset(&data, 0, sizeof(data));
    ioctl(fd, GPIOHANDLE_GET_LINE_VALUES_IOCTL, &data);
    return data.values[0] ? 1 : 0;
}

/* spidev limits a single write() to a few KiB; larger buffers fail with EMSGSIZE. */
#define SPI_CHUNK 2048

static void spi_write_bytes(const uint8_t *buf, size_t len)
{
    const uint8_t *p = buf;
    while(len > 0) {
        size_t chunk = len > SPI_CHUNK ? SPI_CHUNK : len;
        ssize_t n = write(spi_fd, p, chunk);
        if(n <= 0) {
            fprintf(stderr, "spi write failed n=%zd errno=%s\n", n, strerror(errno));
            break;
        }
        p += n;
        len -= (size_t)n;
    }
}

static void lcd_cmd(uint8_t cmd, const uint8_t *params, size_t len)
{
    gpio_set(dc_fd, 0);
    spi_write_bytes(&cmd, 1);
    if(len > 0) {
        gpio_set(dc_fd, 1);
        spi_write_bytes(params, len);
    }
}

static void lcd_set_window(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1)
{
    uint8_t d[4];
    d[0] = x0 >> 8; d[1] = x0 & 0xff; d[2] = x1 >> 8; d[3] = x1 & 0xff;
    lcd_cmd(0x2A, d, 4);
    d[0] = y0 >> 8; d[1] = y0 & 0xff; d[2] = y1 >> 8; d[3] = y1 & 0xff;
    lcd_cmd(0x2B, d, 4);
}

static void lcd_init(void)
{
    chip_fd = open("/dev/gpiochip0", O_RDWR);
    if(chip_fd < 0) { perror("gpiochip0"); _exit(1); }

    dc_fd   = gpio_request(GPIO_DC,   1, 0);
    rst_fd  = gpio_request(GPIO_RST,  1, 1);
    blk_fd  = gpio_request(GPIO_BLK,  1, 0);
    trst_fd = gpio_request(GPIO_TRST, 1, 0);
    tint_fd = gpio_request(GPIO_TINT, 0, 0);
    (void)tint_fd;

    spi_fd = open("/dev/spidev3.0", O_RDWR);
    if(spi_fd < 0) { perror("spidev3.0"); _exit(1); }
    uint8_t mode = 0, bits = 8;
    uint32_t speed = 40000000;
    ioctl(spi_fd, SPI_IOC_WR_MODE, &mode);
    ioctl(spi_fd, SPI_IOC_WR_BITS_PER_WORD, &bits);
    ioctl(spi_fd, SPI_IOC_WR_MAX_SPEED_HZ, &speed);

    gpio_set(rst_fd, 1); usleep(20000);
    gpio_set(rst_fd, 0); usleep(50000);
    gpio_set(rst_fd, 1); usleep(120000);

    lcd_cmd(0x01, NULL, 0); usleep(150000);   /* SWRESET */
    lcd_cmd(0x11, NULL, 0); usleep(120000);   /* SLPOUT */

    uint8_t p = 0x55; lcd_cmd(0x3A, &p, 1);   /* RGB565 */
    p = 0x48;         lcd_cmd(0x36, &p, 1);   /* MADCTL */
    lcd_cmd(0x20, NULL, 0);                   /* INVON */
    lcd_cmd(0x29, NULL, 0); usleep(30000);    /* DISPON */
    gpio_set(blk_fd, 1);                      /* backlight on */

    /* FT6336U must be taken out of reset before register reads work */
    gpio_set(trst_fd, 0); usleep(20000);
    gpio_set(trst_fd, 1); usleep(150000);

    i2c_fd = open("/dev/i2c-0", O_RDWR);
    if(i2c_fd < 0) { perror("i2c-0"); _exit(1); }

    printf("ST7796U + FT6336U ready\n");
}

static void my_flush(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
    int32_t w = area->x2 - area->x1 + 1;
    int32_t h = area->y2 - area->y1 + 1;
    lcd_set_window((uint16_t)area->x1, (uint16_t)area->y1,
                   (uint16_t)area->x2, (uint16_t)area->y2);
    lcd_cmd(0x2C, NULL, 0);
    gpio_set(dc_fd, 1);
    spi_write_bytes(px_map, (size_t)w * (size_t)h * 2u);
    lv_display_flush_ready(disp);
}

static int i2c_read_reg(uint8_t reg, uint8_t *buf, uint8_t len)
{
    struct i2c_msg msgs[2];
    msgs[0].addr = 0x38;
    msgs[0].flags = 0;
    msgs[0].len = 1;
    msgs[0].buf = &reg;
    msgs[1].addr = 0x38;
    msgs[1].flags = I2C_M_RD;
    msgs[1].len = len;
    msgs[1].buf = buf;
    struct i2c_rdwr_ioctl_data rdwr;
    rdwr.msgs = msgs;
    rdwr.nmsgs = 2;
    return ioctl(i2c_fd, I2C_RDWR, &rdwr) < 0 ? -1 : 0;
}

static void my_touch(lv_indev_t *indev, lv_indev_data_t *data)
{
    uint8_t b[6] = {0};
    if(i2c_read_reg(0x02, b, 6) == 0 && (b[0] & 0x0f) > 0) {
        data->point.x = ((b[1] & 0x0f) << 8) | b[2];
        data->point.y = ((b[3] & 0x0f) << 8) | b[4];
        data->state = LV_INDEV_STATE_PRESSED;
    } else {
        data->state = LV_INDEV_STATE_RELEASED;
    }
}

/* ---------------- UI ---------------- */
LV_FONT_DECLARE(lv_font_montserrat_20);
LV_FONT_DECLARE(lv_font_montserrat_28);
LV_FONT_DECLARE(lv_font_montserrat_48);
/* 精简中文字体：只含界面用到的汉字 + ASCII，由 simhei.ttf 生成 */
LV_FONT_DECLARE(lv_font_cn_16);
LV_FONT_DECLARE(lv_font_cn_20);
LV_FONT_DECLARE(lv_font_cn_28);

static lv_obj_t *scr_home, *scr_env, *scr_clock, *scr_audio;
static lv_obj_t *lbl_time, *lbl_date, *lbl_temp, *lbl_humi, *lbl_air;
static lv_obj_t *bar_temp, *bar_humi, *bar_pm, *bar_co2;
static lv_obj_t *lbl_vtemp, *lbl_vhumi, *lbl_vpm, *lbl_vco2;
static lv_obj_t *lbl_clock_time, *lbl_clock_date, *arc_sec;
static lv_obj_t *lbl_audio_status;

/* ---- audio record/play state ---- */
#define REC_FILE "/tmp/audio_rec.wav"   /* /tmp is writable for any board user */
static pid_t audio_pid = -1;          /* >0 while arecord/aplay child is running */
static uint32_t audio_start_ms = 0;
static void audio_update_status(lv_timer_t *t);
static uint32_t now_ms(void);

static void style_screen(lv_obj_t *scr)
{
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x0E141B), 0);
    lv_obj_set_style_text_color(scr, lv_color_hex(0xE6EDF3), 0);
}

static void title_on(lv_obj_t *scr, const char *text)
{
    lv_obj_t *lab = lv_label_create(scr);
    lv_label_set_text(lab, text);
    lv_obj_set_style_text_font(lab, &lv_font_cn_28, 0);
    lv_obj_set_style_text_color(lab, lv_color_hex(0x4FC3F7), 0);
    lv_obj_align(lab, LV_ALIGN_TOP_LEFT, 12, 10);
}

static lv_obj_t *card_create(lv_obj_t *parent, int x, int y, int w, int h,
                             const char *name, const lv_font_t *font)
{
    lv_obj_t *card = lv_obj_create(parent);
    lv_obj_set_size(card, w, h);
    lv_obj_set_pos(card, x, y);
    lv_obj_set_style_bg_color(card, lv_color_hex(0x1B2531), 0);
    lv_obj_set_style_border_color(card, lv_color_hex(0x31465A), 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_radius(card, 10, 0);
    lv_obj_set_style_pad_all(card, 8, 0);

    lv_obj_t *t = lv_label_create(card);
    lv_label_set_text(t, name);
    lv_obj_set_style_text_font(t, &lv_font_cn_16, 0);
    lv_obj_set_style_text_color(t, lv_color_hex(0x8FA3B8), 0);
    lv_obj_align(t, LV_ALIGN_TOP_LEFT, 2, 0);

    lv_obj_t *v = lv_label_create(card);
    lv_label_set_text(v, "--");
    lv_obj_set_style_text_font(v, font, 0);
    lv_obj_set_style_text_color(v, lv_color_hex(0xFFFFFF), 0);
    lv_obj_align(v, LV_ALIGN_CENTER, 0, 10);
    return v;
}

static void btn_cb_home(lv_event_t *e)
{
    (void)e; printf("BTN HOME\n"); fflush(stdout); lv_screen_load(scr_home);
}
static void btn_cb_env(lv_event_t *e)
{
    (void)e; printf("BTN ENV\n"); fflush(stdout); lv_screen_load(scr_env);
}
static void btn_cb_clock(lv_event_t *e)
{
    (void)e; printf("BTN CLOCK\n"); fflush(stdout); lv_screen_load(scr_clock);
}
static void btn_cb_audio(lv_event_t *e)
{
    (void)e; printf("BTN AUDIO\n"); fflush(stdout); lv_screen_load(scr_audio);
}

/* Run a blocking audio command in a child process so the LVGL UI stays responsive. */
static void audio_spawn(const char *label, const char *cmd)
{
    if(audio_pid > 0) {
        lv_label_set_text(lbl_audio_status, "忙碌中...");
        return;
    }
    pid_t pid = fork();
    if(pid == 0) {
        /* child */
        system(cmd);
        _exit(0);
    } else if(pid > 0) {
        audio_pid = pid;
        audio_start_ms = now_ms();
        lv_label_set_text(lbl_audio_status, label);
        printf("AUDIO start: %s (pid=%d)\n", label, pid);
        fflush(stdout);
    } else {
        lv_label_set_text(lbl_audio_status, "启动失败");
    }
}

static void btn_cb_record(lv_event_t *e)
{
    (void)e;
    printf("BTN RECORD\n"); fflush(stdout);
    audio_spawn("录音中 6秒...",
        "arecord -D hw:0,0 -f S32_LE -r 48000 -c 2 -d 6 " REC_FILE " >/dev/null 2>&1");
}

static void btn_cb_play(lv_event_t *e)
{
    (void)e;
    printf("BTN PLAY\n"); fflush(stdout);
    audio_spawn("播放中...",
        "test -f " REC_FILE " && aplay -D plughw:0,0 " REC_FILE " >/dev/null 2>&1");
}

/* ---- shutdown confirmation dialog ---- */
static lv_obj_t *shutdown_mbox = NULL;

static void mbox_btn_cancel(lv_event_t *e)
{
    (void)e;
    printf("SHUTDOWN canceled\n"); fflush(stdout);
    lv_msgbox_close(shutdown_mbox);
    shutdown_mbox = NULL;
}

static void mbox_btn_confirm(lv_event_t *e)
{
    (void)e;
    printf("SHUTDOWN confirmed -> poweroff\n"); fflush(stdout);
    lv_msgbox_close(shutdown_mbox);
    shutdown_mbox = NULL;
    lv_label_set_text(lbl_audio_status, "关机中...");
    lv_refr_now(NULL);
    /* fork so the UI can repaint the message before the system goes down */
    pid_t pid = fork();
    if(pid == 0) {
        system("sync; /sbin/poweroff >/dev/null 2>&1");
        _exit(0);
    }
}

static void btn_cb_shutdown(lv_event_t *e)
{
    (void)e;
    printf("BTN SHUTDOWN -> confirm dialog\n"); fflush(stdout);
    if(shutdown_mbox != NULL) return;   /* already open, ignore repeated taps */

    shutdown_mbox = lv_msgbox_create(NULL);
    lv_obj_set_width(shutdown_mbox, 260);
    lv_obj_center(shutdown_mbox);
    lv_obj_set_style_text_font(shutdown_mbox, &lv_font_cn_20, 0);

    lv_obj_t *title = lv_msgbox_add_title(shutdown_mbox, "关机提示");
    lv_obj_set_style_text_font(title, &lv_font_cn_20, 0);

    lv_obj_t *txt = lv_msgbox_add_text(shutdown_mbox, "确定要关机吗？");
    lv_obj_set_style_text_font(txt, &lv_font_cn_16, 0);

    lv_obj_t *btn_no = lv_msgbox_add_footer_button(shutdown_mbox, "取消");
    lv_obj_set_style_text_font(btn_no, &lv_font_cn_16, 0);
    lv_obj_add_event_cb(btn_no, mbox_btn_cancel, LV_EVENT_CLICKED, NULL);

    lv_obj_t *btn_yes = lv_msgbox_add_footer_button(shutdown_mbox, "确定");
    lv_obj_set_style_text_font(btn_yes, &lv_font_cn_16, 0);
    lv_obj_add_event_cb(btn_yes, mbox_btn_confirm, LV_EVENT_CLICKED, NULL);
}

static void nav_button(lv_obj_t *parent, const char *text, int x,
                       lv_event_cb_t cb)
{
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_set_size(btn, 70, 38);
    lv_obj_set_pos(btn, x, 6);
    lv_obj_set_style_bg_color(btn, lv_color_hex(0x24627A), 0);
    lv_obj_set_style_radius(btn, 8, 0);
    lv_obj_set_style_border_width(btn, 0, 0);
    lv_obj_t *lab = lv_label_create(btn);
    lv_label_set_text(lab, text);
    lv_obj_set_style_text_font(lab, &lv_font_cn_16, 0);
    lv_obj_center(lab);
    lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, NULL);
}

static void add_nav(lv_obj_t *scr)
{
    lv_obj_t *bar = lv_obj_create(scr);
    lv_obj_set_size(bar, 304, 50);
    lv_obj_set_pos(bar, 8, 420);
    lv_obj_set_style_bg_color(bar, lv_color_hex(0x141D27), 0);
    lv_obj_set_style_border_width(bar, 0, 0);
    lv_obj_set_style_pad_all(bar, 0, 0);
    lv_obj_set_style_radius(bar, 10, 0);

    nav_button(bar, "主页",   4,   btn_cb_home);
    nav_button(bar, "环境",   78,  btn_cb_env);
    nav_button(bar, "时钟",   152, btn_cb_clock);
    nav_button(bar, "音频",   226, btn_cb_audio);
}

static void build_ui(void)
{
    /* ---- home ---- */
    scr_home = lv_obj_create(NULL);
    style_screen(scr_home);
    title_on(scr_home, "家庭环境监测");

    lbl_time = lv_label_create(scr_home);
    lv_label_set_text(lbl_time, "--:--:--");
    lv_obj_set_style_text_font(lbl_time, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(lbl_time, lv_color_hex(0xFFFFFF), 0);
    lv_obj_align(lbl_time, LV_ALIGN_TOP_LEFT, 18, 52);

    lbl_date = lv_label_create(scr_home);
    lv_label_set_text(lbl_date, "----");
    lv_obj_set_style_text_font(lbl_date, &lv_font_cn_20, 0);
    lv_obj_set_style_text_color(lbl_date, lv_color_hex(0x9FB3C8), 0);
    lv_obj_align(lbl_date, LV_ALIGN_TOP_LEFT, 20, 112);

    lbl_temp = card_create(scr_home, 10, 158, 145, 112, "温度", &lv_font_montserrat_28);
    lbl_humi = card_create(scr_home, 165, 158, 145, 112, "湿度", &lv_font_montserrat_28);
    lbl_air  = card_create(scr_home, 10, 282, 300, 112, "空气质量", &lv_font_cn_28);
    lv_obj_t *note = lv_label_create(scr_home);
    lv_label_set_text(note, "模拟数据");
    lv_obj_set_style_text_font(note, &lv_font_cn_16, 0);
    lv_obj_set_style_text_color(note, lv_color_hex(0x607D8B), 0);
    lv_obj_align(note, LV_ALIGN_TOP_LEFT, 20, 395);
    add_nav(scr_home);

    /* ---- environment detail ---- */
    scr_env = lv_obj_create(NULL);
    style_screen(scr_env);
    title_on(scr_env, "环境详情");

    lv_obj_t *labels[4] = {NULL};
    const char *names[4] = {"温度", "湿度", "颗粒物 PM2.5", "二氧化碳 CO2"};
    for(int i = 0; i < 4; i++) {
        labels[i] = lv_label_create(scr_env);
        lv_label_set_text(labels[i], names[i]);
        lv_obj_set_style_text_font(labels[i], &lv_font_cn_16, 0);
        lv_obj_set_style_text_color(labels[i], lv_color_hex(0x9FB3C8), 0);
        lv_obj_align(labels[i], LV_ALIGN_TOP_LEFT, 16, 62 + i * 84);
    }
    lv_obj_t *bars[4];
    for(int i = 0; i < 4; i++) {
        bars[i] = lv_bar_create(scr_env);
        lv_obj_set_size(bars[i], 288, 22);
        lv_obj_set_pos(bars[i], 16, 86 + i * 84);
        lv_bar_set_range(bars[i], 0, 100);
        lv_obj_set_style_bg_color(bars[i], lv_color_hex(0x1B2531), 0);
        lv_obj_set_style_bg_color(bars[i], lv_color_hex(0x4FC3F7), LV_PART_INDICATOR);
    }
    bar_temp = bars[0]; bar_humi = bars[1]; bar_pm = bars[2]; bar_co2 = bars[3];

    lbl_vtemp = lv_label_create(scr_env);
    lbl_vhumi = lv_label_create(scr_env);
    lbl_vpm   = lv_label_create(scr_env);
    lbl_vco2  = lv_label_create(scr_env);
    lv_obj_t *vals[4] = {lbl_vtemp, lbl_vhumi, lbl_vpm, lbl_vco2};
    for(int i = 0; i < 4; i++) {
        lv_label_set_text(vals[i], "0");
        lv_obj_set_style_text_font(vals[i], &lv_font_montserrat_20, 0);
        lv_obj_align(vals[i], LV_ALIGN_TOP_RIGHT, -16, 62 + i * 84);
    }
    add_nav(scr_env);

    /* ---- clock ---- */
    scr_clock = lv_obj_create(NULL);
    style_screen(scr_clock);
    title_on(scr_clock, "时钟");

    arc_sec = lv_arc_create(scr_clock);
    lv_obj_set_size(arc_sec, 210, 210);
    lv_obj_align(arc_sec, LV_ALIGN_TOP_MID, 0, 58);
    lv_arc_set_range(arc_sec, 0, 59);
    lv_arc_set_value(arc_sec, 0);
    lv_obj_set_style_arc_color(arc_sec, lv_color_hex(0x223040), LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc_sec, 10, LV_PART_MAIN);
    lv_obj_set_style_arc_color(arc_sec, lv_color_hex(0x4FC3F7), LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(arc_sec, 10, LV_PART_INDICATOR);
    lv_obj_remove_style(arc_sec, NULL, LV_PART_KNOB);

    lbl_clock_time = lv_label_create(scr_clock);
    lv_label_set_text(lbl_clock_time, "--:--:--");
    lv_obj_set_style_text_font(lbl_clock_time, &lv_font_montserrat_28, 0);
    lv_obj_align(lbl_clock_time, LV_ALIGN_CENTER, 0, -10);

    lbl_clock_date = lv_label_create(scr_clock);
    lv_label_set_text(lbl_clock_date, "----");
    lv_obj_set_style_text_font(lbl_clock_date, &lv_font_cn_20, 0);
    lv_obj_set_style_text_color(lbl_clock_date, lv_color_hex(0x9FB3C8), 0);
    lv_obj_align(lbl_clock_date, LV_ALIGN_TOP_MID, 0, 292);
    add_nav(scr_clock);

    /* ---- audio record / play ---- */
    scr_audio = lv_obj_create(NULL);
    style_screen(scr_audio);
    title_on(scr_audio, "音频测试");

    lbl_audio_status = lv_label_create(scr_audio);
    lv_label_set_text(lbl_audio_status, "空闲");
    lv_obj_set_style_text_font(lbl_audio_status, &lv_font_cn_28, 0);
    lv_obj_set_style_text_color(lbl_audio_status, lv_color_hex(0x4FC3F7), 0);
    lv_obj_align(lbl_audio_status, LV_ALIGN_TOP_MID, 0, 70);

    /* record button */
    lv_obj_t *btn_rec = lv_button_create(scr_audio);
    lv_obj_set_size(btn_rec, 130, 64);
    lv_obj_set_pos(btn_rec, 16, 140);
    lv_obj_set_style_bg_color(btn_rec, lv_color_hex(0x2E7D52), 0);
    lv_obj_set_style_radius(btn_rec, 10, 0);
    lv_obj_set_style_border_width(btn_rec, 0, 0);
    lv_obj_t *lab_rec = lv_label_create(btn_rec);
    lv_label_set_text(lab_rec, "录音");
    lv_obj_set_style_text_font(lab_rec, &lv_font_cn_28, 0);
    lv_obj_center(lab_rec);
    lv_obj_add_event_cb(btn_rec, btn_cb_record, LV_EVENT_CLICKED, NULL);

    /* play button */
    lv_obj_t *btn_play = lv_button_create(scr_audio);
    lv_obj_set_size(btn_play, 130, 64);
    lv_obj_set_pos(btn_play, 174, 140);
    lv_obj_set_style_bg_color(btn_play, lv_color_hex(0x24627A), 0);
    lv_obj_set_style_radius(btn_play, 10, 0);
    lv_obj_set_style_border_width(btn_play, 0, 0);
    lv_obj_t *lab_play = lv_label_create(btn_play);
    lv_label_set_text(lab_play, "播放");
    lv_obj_set_style_text_font(lab_play, &lv_font_cn_28, 0);
    lv_obj_center(lab_play);
    lv_obj_add_event_cb(btn_play, btn_cb_play, LV_EVENT_CLICKED, NULL);

    lv_obj_t *audio_hint = lv_label_create(scr_audio);
    lv_label_set_text(audio_hint, "录音6秒 保存到本机");
    lv_obj_set_style_text_font(audio_hint, &lv_font_cn_16, 0);
    lv_obj_set_style_text_color(audio_hint, lv_color_hex(0x607D8B), 0);
    lv_obj_align(audio_hint, LV_ALIGN_TOP_MID, 0, 220);

    /* shutdown button */
    lv_obj_t *btn_off = lv_button_create(scr_audio);
    lv_obj_set_size(btn_off, 288, 56);
    lv_obj_set_pos(btn_off, 16, 258);
    lv_obj_set_style_bg_color(btn_off, lv_color_hex(0xA33232), 0);
    lv_obj_set_style_radius(btn_off, 10, 0);
    lv_obj_set_style_border_width(btn_off, 0, 0);
    lv_obj_t *lab_off = lv_label_create(btn_off);
    lv_label_set_text(lab_off, "关机");
    lv_obj_set_style_text_font(lab_off, &lv_font_cn_28, 0);
    lv_obj_center(lab_off);
    lv_obj_add_event_cb(btn_off, btn_cb_shutdown, LV_EVENT_CLICKED, NULL);

    add_nav(scr_audio);

    lv_screen_load(scr_home);
}

static void update_cb(lv_timer_t *timer)
{
    (void)timer;
    time_t now = time(NULL);
    struct tm *tm = localtime(&now);
    char buf[64];
    static const char *week_cn[7] = {
        "星期日", "星期一", "星期二", "星期三", "星期四", "星期五", "星期六"
    };

    strftime(buf, sizeof(buf), "%H:%M:%S", tm);
    lv_label_set_text(lbl_time, buf);
    lv_label_set_text(lbl_clock_time, buf);
    int wday = tm->tm_wday;
    if(wday < 0 || wday > 6) wday = 0;
    snprintf(buf, sizeof(buf), "%04d-%02d-%02d  %s",
             tm->tm_year + 1900, tm->tm_mon + 1, tm->tm_mday, week_cn[wday]);
    lv_label_set_text(lbl_date, buf);
    lv_label_set_text(lbl_clock_date, buf);
    lv_arc_set_value(arc_sec, tm->tm_sec);

    /* Simulated environmental readings; replace with real sensors if present. */
    double t = (double)now;
    float temp = 25.5f + 2.0f * (float)sin(t / 120.0);
    float humi = 55.0f + 9.0f * (float)sin(t / 90.0 + 1.0);
    float pm   = 32.0f + 18.0f * (float)sin(t / 70.0 + 2.0);
    if(pm < 0) pm = 0;
    float co2  = 650.0f + 130.0f * (float)sin(t / 100.0 + 0.5);
    int air = (int)(100 - pm / 2.0f);

    lv_label_set_text_fmt(lbl_temp, "%.1f C", temp);
    lv_label_set_text_fmt(lbl_humi, "%.0f %%", humi);
    lv_label_set_text_fmt(lbl_air,  "%d  (PM2.5 %.0f)", air, pm);

    lv_bar_set_value(bar_temp, (int)((temp - 15.0f) * 4.0f), LV_ANIM_OFF);
    lv_bar_set_value(bar_humi, (int)humi, LV_ANIM_OFF);
    lv_bar_set_value(bar_pm,   (int)pm, LV_ANIM_OFF);
    lv_bar_set_value(bar_co2,  (int)((co2 - 400.0f) / 12.0f), LV_ANIM_OFF);
    lv_label_set_text_fmt(lbl_vtemp, "%.1f", temp);
    lv_label_set_text_fmt(lbl_vhumi, "%.0f", humi);
    lv_label_set_text_fmt(lbl_vpm,   "%.0f", pm);
    lv_label_set_text_fmt(lbl_vco2,  "%.0f", co2);
}

static void audio_update_status(lv_timer_t *t)
{
    (void)t;
    if(audio_pid > 0) {
        int status = 0;
        pid_t r = waitpid(audio_pid, &status, WNOHANG);
        if(r == audio_pid) {
            /* child finished */
            audio_pid = -1;
            if(WIFEXITED(status) && WEXITSTATUS(status) == 0)
                lv_label_set_text(lbl_audio_status, "完成");
            else
                lv_label_set_text(lbl_audio_status, "未完成(无文件?)");
            printf("AUDIO done status=%d\n", status);
            fflush(stdout);
        }
    }
}

static uint32_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000ULL + ts.tv_nsec / 1000000ULL);
}

int main(void)
{
    lcd_init();

    lv_init();
    lv_display_t *disp = lv_display_create(LCD_W, LCD_H);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565_SWAPPED);
    static uint8_t draw_buf[LCD_W * 40 * 2];
    lv_display_set_buffers(disp, draw_buf, NULL, sizeof(draw_buf),
                           LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, my_flush);

    lv_indev_t *indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, my_touch);

    build_ui();
    update_cb(NULL);
    lv_timer_create(update_cb, 1000, NULL);
    lv_timer_create(audio_update_status, 200, NULL);

    printf("LVGL 9.6.0-lite UI running, touch HOME/ENV/CLOCK/AUDIO to switch\n");
    fflush(stdout);

    uint32_t last = now_ms();
    for(;;) {
        uint32_t cur = now_ms();
        lv_tick_inc(cur - last);
        last = cur;
        lv_timer_handler();
        usleep(5000);
    }
    return 0;
}
