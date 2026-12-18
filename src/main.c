// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2025 zzzz0317

#include "lvgl/lvgl.h"
// #include "lvgl/demos/lv_demos.h"
#include "ui/ui.h"
#include <unistd.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sysinfo.h>
#include <ctype.h>

#include <sys/ioctl.h>
#include <net/if.h>
#include <arpa/inet.h>
#include <netinet/in.h>

#define UNKNOWN_VALUE_REPLACE_STRING "未知"
#define UNKNOWN_IP_REPLACE_STRING "无IP地址或接口不存在"
#define DEFAULT_VALUE_SIZE 64

#define MAX_IP_ADDR_LEN 16

static const char *getenv_default(const char *name, const char *dflt)
{
    return getenv(name) ?: dflt;
}

static void lv_linux_disp_init(void)
{
    const char *device = getenv_default("LV_LINUX_FBDEV_DEVICE", "/dev/fb0");
    if (device && device[0] != '\0') {
        printf("Environment variable LV_LINUX_FBDEV_DEVICE is set: %s\n", device);
    } else if (access("/dev/fb1", F_OK) == 0) {
        device = "/dev/fb1";
    } else if (access("/dev/fb0", F_OK) == 0) {
        device = "/dev/fb0";
    } else {
        fprintf(stderr, "Error: No suitable framebuffer device found!\n");
        exit(EXIT_FAILURE);
    }
    printf("Using framebuffer device: %s\n", device);
    lv_display_t *disp = lv_linux_fbdev_create();
    lv_linux_fbdev_set_file(disp, device);
}

void format_memory_size(long bytes, char *buffer)
{
    const double MiB = 1024 * 1024;
    const double GiB = 1024 * 1024 * 1024;

    if (bytes >= GiB)
    {
        double gib = bytes / GiB;
        sprintf(buffer, "%.2fG", gib);
    }
    else
    {
        double mib = bytes / MiB;
        sprintf(buffer, "%.2fM", mib);
    }
}

int read_file_to_string(char *dest, size_t dest_size, const char *filename)
{
    if (dest == NULL || dest_size == 0 || filename == NULL)
    {
        return -1;
    }

    FILE *file = fopen(filename, "r");
    if (file == NULL)
    {
        return -1;
    }

    size_t bytes_read = 0;
    int c;

    while (bytes_read < dest_size - 1 && (c = fgetc(file)) != EOF)
    {
        dest[bytes_read++] = (char)c;
    }

    dest[bytes_read] = '\0';

    fclose(file);
    return (int)bytes_read;
}

int get_interface_ipv4_address(const char *iface_name, char *ip_addr, size_t ip_addr_len)
{
    int sockfd;
    struct ifreq ifr;
    struct sockaddr_in *sin;

    if (iface_name == NULL || ip_addr == NULL || ip_addr_len < MAX_IP_ADDR_LEN)
    {
        return -1;
    }

    sockfd = socket(AF_INET, SOCK_DGRAM, 0);
    if (sockfd < 0)
    {
        perror("socket");
        return -1;
    }

    strncpy(ifr.ifr_name, iface_name, IFNAMSIZ - 1);
    ifr.ifr_name[IFNAMSIZ - 1] = '\0';

    if (ioctl(sockfd, SIOCGIFADDR, &ifr) == -1)
    {
        close(sockfd);
        return -1; // 接口不存在或没有IP地址
    }

    sin = (struct sockaddr_in *)&ifr.ifr_addr;
    const char *ip = inet_ntoa(sin->sin_addr);

    if (ip != NULL)
    {
        strncpy(ip_addr, ip, ip_addr_len - 1);
        ip_addr[ip_addr_len - 1] = '\0';
        close(sockfd);
        return 0;
    }

    close(sockfd);
    return -1;
}

int get_first_wwan_ipv4_address(char *ip_addr, size_t ip_addr_len)
{
    struct if_nameindex *if_ni, *if_entry;

    if_ni = if_nameindex();
    if (if_ni == NULL)
    {
        perror("if_nameindex");
        return -1;
    }

    for (if_entry = if_ni; if_entry->if_index != 0; if_entry++)
    {
        // 检查是否是wwan接口 (wwan0, wwan1, wwan2等) 或 rmnet_mhi 接口
        if (strncmp(if_entry->if_name, "wwan", 4) == 0 || strncmp(if_entry->if_name, "rmnet_mhi", 9) == 0)
        {
            if (get_interface_ipv4_address(if_entry->if_name, ip_addr, ip_addr_len) == 0)
            {
                if_freenameindex(if_ni);
                return 0; // 成功找到接口并获取IP
            }
        }
    }

    if_freenameindex(if_ni);
    return -1; // 没有找到有IP的接口
}

static int get_nf_conntrack_count(void)
{
    FILE *fp = fopen("/proc/net/nf_conntrack", "r");
    if (fp == NULL)
    {
        return -1;
    }

    char line[512];
    int count = 0;
    while (fgets(line, sizeof(line), fp) != NULL)
    {
        count++;
    }
    fclose(fp);
    return count;
}

static int count_arp_online(void)
{
    FILE *fp = fopen("/proc/net/arp", "r");
    if (fp == NULL)
    {
        return -1;
    }

    char line[256];
    int count = 0;
    bool is_header = true;
    while (fgets(line, sizeof(line), fp) != NULL)
    {
        if (is_header)
        {
            is_header = false;
            continue;
        }

        char ip[16], hw_type[8], flags[8], hw_addr[18], mask[8], device[16];
        if (sscanf(line, "%15s %7s %7s %17s %7s %15s",
                   ip, hw_type, flags, hw_addr, mask, device) == 6 &&
            strcmp(flags, "0x2") == 0)
        {
            count++;
        }
    }
    fclose(fp);
    return count;
}

static uint32_t update_screen_data_time_counter = 0;
static uint32_t update_modem_data_time_counter = 10;

static long memory_total_bytes = 0;
static char buf_memory_total_bytes[DEFAULT_VALUE_SIZE];

static char buf_load_avg[DEFAULT_VALUE_SIZE];
static char buf_memory[DEFAULT_VALUE_SIZE];
static char buf_uptime[DEFAULT_VALUE_SIZE];
static char buf_local_time[DEFAULT_VALUE_SIZE];
static char buf_modem_ip[DEFAULT_VALUE_SIZE];
static char buf_wan_ip[DEFAULT_VALUE_SIZE];
static char buf_lan_ip[DEFAULT_VALUE_SIZE];
static char buf_active_connect[DEFAULT_VALUE_SIZE];
static char buf_arp_count[DEFAULT_VALUE_SIZE];

#define MAX_MODEMS 8
#define PAGE_HOLD_MS 5000

typedef struct {
    char temperature[DEFAULT_VALUE_SIZE];
    char voltage[DEFAULT_VALUE_SIZE];
    char isp[DEFAULT_VALUE_SIZE];
    char networkmode[DEFAULT_VALUE_SIZE];
    char rsrq[DEFAULT_VALUE_SIZE];
    char rsrp[DEFAULT_VALUE_SIZE];
    char sinr[DEFAULT_VALUE_SIZE];
    int rsrq_val, rsrq_min, rsrq_max;
    int rsrp_val, rsrp_min, rsrp_max;
    int sinr_val, sinr_min, sinr_max;
} modem_data_t;

static modem_data_t modems[MAX_MODEMS];
static int modem_count = 0;
static int active_modem_index = 0;

static void copy_value(char *dest, size_t dest_size, const char *src)
{
    if (dest == NULL || dest_size == 0)
    {
        return;
    }
    if (src == NULL)
    {
        src = "";
    }
    snprintf(dest, dest_size, "%s", src);
}

static int parse_signal_int(const char *value)
{
    if (value == NULL)
    {
        return 0;
    }
    double d = atof(value);
    return (int)(d >= 0 ? d + 0.5 : d - 0.5);
}

static void set_label_text_safe(lv_obj_t *label, const char *text)
{
    if (label != NULL && text != NULL)
    {
        lv_label_set_text(label, text);
    }
}

static void init_modem_data(modem_data_t *m)
{
    copy_value(m->temperature, sizeof(m->temperature), UNKNOWN_VALUE_REPLACE_STRING);
    copy_value(m->voltage, sizeof(m->voltage), UNKNOWN_VALUE_REPLACE_STRING);
    copy_value(m->isp, sizeof(m->isp), UNKNOWN_VALUE_REPLACE_STRING);
    copy_value(m->networkmode, sizeof(m->networkmode), UNKNOWN_VALUE_REPLACE_STRING);
    copy_value(m->rsrq, sizeof(m->rsrq), UNKNOWN_VALUE_REPLACE_STRING);
    copy_value(m->rsrp, sizeof(m->rsrp), UNKNOWN_VALUE_REPLACE_STRING);
    copy_value(m->sinr, sizeof(m->sinr), UNKNOWN_VALUE_REPLACE_STRING);
    m->rsrq_val = 0; m->rsrq_min = 0; m->rsrq_max = 1;
    m->rsrp_val = 0; m->rsrp_min = 0; m->rsrp_max = 1;
    m->sinr_val = 0; m->sinr_min = 0; m->sinr_max = 1;
}

static int total_page_count(void)
{
    return 2 + modem_count;
}

static void set_page_label(lv_obj_t *label, int page)
{
    char buf[16];
    if (label == NULL)
    {
        return;
    }
    snprintf(buf, sizeof(buf), "(%d/%d)", page, total_page_count());
    lv_label_set_text(label, buf);
}

static void update_page_labels(void)
{
    set_page_label(ui_txtSystemStatus1, 1);
    set_page_label(ui_txtNetworkInfo1, 2);
    if (modem_count > 0)
    {
        int idx = active_modem_index;
        if (idx < 0 || idx >= modem_count)
        {
            idx = 0;
        }
        set_page_label(ui_txtModemInfo1, 3 + idx);
    }
    else
    {
        set_label_text_safe(ui_txtModemInfo1, "(-/-)");
    }
}

static void update_signal_bar(lv_obj_t *bar, int min_value, int max_value, int value)
{
    if (bar == NULL)
    {
        return;
    }
    if (max_value <= min_value)
    {
        min_value = 0;
        max_value = 1;
        value = 0;
    }
    lv_bar_set_range(bar, min_value, max_value);
    lv_bar_set_value(bar, value, LV_ANIM_OFF);
}

static void apply_active_modem_to_ui(void)
{
    if (modem_count <= 0)
    {
        active_modem_index = 0;
        set_label_text_safe(ui_valModemTempature, UNKNOWN_VALUE_REPLACE_STRING);
        set_label_text_safe(ui_valModemVoltage, UNKNOWN_VALUE_REPLACE_STRING);
        set_label_text_safe(ui_valModemISP, UNKNOWN_VALUE_REPLACE_STRING);
        set_label_text_safe(ui_valModemNetworkType, UNKNOWN_VALUE_REPLACE_STRING);
        set_label_text_safe(ui_valModemRsrqName, "RSRQ");
        set_label_text_safe(ui_valModemRsrqValue, "-");
        set_label_text_safe(ui_valModemRsrpName, "RSRP");
        set_label_text_safe(ui_valModemRsrpValue, "-");
        set_label_text_safe(ui_valModemSinrName, "SINR");
        set_label_text_safe(ui_valModemSinrValue, "-");
        update_signal_bar(ui_valModemRsrqBar, 0, 1, 0);
        update_signal_bar(ui_valModemRsrpBar, 0, 1, 0);
        update_signal_bar(ui_valModemSinrBar, 0, 1, 0);
        set_label_text_safe(ui_txtModemInfo, "调制解调器信息");
        update_page_labels();
        return;
    }

    if (active_modem_index < 0 || active_modem_index >= modem_count)
    {
        active_modem_index = 0;
    }

    modem_data_t *m = &modems[active_modem_index];
    set_label_text_safe(ui_valModemTempature, m->temperature);
    set_label_text_safe(ui_valModemVoltage, m->voltage);
    set_label_text_safe(ui_valModemISP, m->isp);
    set_label_text_safe(ui_valModemNetworkType, m->networkmode);
    set_label_text_safe(ui_valModemRsrqName, "RSRQ");
    set_label_text_safe(ui_valModemRsrqValue, m->rsrq);
    set_label_text_safe(ui_valModemRsrpName, "RSRP");
    set_label_text_safe(ui_valModemRsrpValue, m->rsrp);
    set_label_text_safe(ui_valModemSinrName, "SINR");
    set_label_text_safe(ui_valModemSinrValue, m->sinr);
    update_signal_bar(ui_valModemRsrqBar, m->rsrq_min, m->rsrq_max, m->rsrq_val);
    update_signal_bar(ui_valModemRsrpBar, m->rsrp_min, m->rsrp_max, m->rsrp_val);
    update_signal_bar(ui_valModemSinrBar, m->sinr_min, m->sinr_max, m->sinr_val);

    char title[DEFAULT_VALUE_SIZE];
    snprintf(title, sizeof(title), "调制解调器信息 %d/%d", active_modem_index + 1, modem_count);
    set_label_text_safe(ui_txtModemInfo, title);
    update_page_labels();
}

void parse_modem_info(void)
{
    for (int i = 0; i < MAX_MODEMS; i++)
    {
        init_modem_data(&modems[i]);
    }
    modem_count = 0;

    FILE *fp = popen("/usr/bin/python3 /usr/zz/modem_info.py", "r");
    if (fp != NULL)
    {
        char line[512];
        while (fgets(line, sizeof(line), fp) != NULL)
        {
            line[strcspn(line, "\r\n")] = '\0';
            char *colon = strchr(line, ':');
            if (colon == NULL)
            {
                continue;
            }
            *colon = '\0';
            const char *key = line;
            const char *value = colon + 1;

            if (strcmp(key, "modem_count") == 0)
            {
                int count = atoi(value);
                if (count < 0)
                {
                    count = 0;
                }
                if (count > MAX_MODEMS)
                {
                    count = MAX_MODEMS;
                }
                modem_count = count;
                continue;
            }

            if (strncmp(key, "modem", 5) != 0 || !isdigit((unsigned char)key[5]))
            {
                continue;
            }
            char *endptr = NULL;
            long idx = strtol(key + 5, &endptr, 10);
            if (idx < 0 || idx >= MAX_MODEMS || endptr == NULL || *endptr != '_')
            {
                continue;
            }
            const char *field = endptr + 1;
            modem_data_t *m = &modems[idx];

            if (strcmp(field, "temperature") == 0)
                copy_value(m->temperature, sizeof(m->temperature), value);
            else if (strcmp(field, "voltage") == 0)
                copy_value(m->voltage, sizeof(m->voltage), value);
            else if (strcmp(field, "isp") == 0)
                copy_value(m->isp, sizeof(m->isp), value);
            else if (strcmp(field, "networkmode") == 0)
                copy_value(m->networkmode, sizeof(m->networkmode), value);
            else if (strcmp(field, "rsrq") == 0)
                copy_value(m->rsrq, sizeof(m->rsrq), value);
            else if (strcmp(field, "rsrqvalue") == 0)
                m->rsrq_val = parse_signal_int(value);
            else if (strcmp(field, "rsrqmin") == 0)
                m->rsrq_min = parse_signal_int(value);
            else if (strcmp(field, "rsrqmax") == 0)
                m->rsrq_max = parse_signal_int(value);
            else if (strcmp(field, "rsrp") == 0)
                copy_value(m->rsrp, sizeof(m->rsrp), value);
            else if (strcmp(field, "rsrpvalue") == 0)
                m->rsrp_val = parse_signal_int(value);
            else if (strcmp(field, "rsrpmin") == 0)
                m->rsrp_min = parse_signal_int(value);
            else if (strcmp(field, "rsrpmax") == 0)
                m->rsrp_max = parse_signal_int(value);
            else if (strcmp(field, "sinr") == 0)
                copy_value(m->sinr, sizeof(m->sinr), value);
            else if (strcmp(field, "sinrvalue") == 0)
                m->sinr_val = parse_signal_int(value);
            else if (strcmp(field, "sinrmin") == 0)
                m->sinr_min = parse_signal_int(value);
            else if (strcmp(field, "sinrmax") == 0)
                m->sinr_max = parse_signal_int(value);
        }
        pclose(fp);
    }

    if (modem_count > MAX_MODEMS)
    {
        modem_count = MAX_MODEMS;
    }
    if (modem_count < 0)
    {
        modem_count = 0;
    }
    if (modem_count > 0 && (active_modem_index < 0 || active_modem_index >= modem_count))
    {
        active_modem_index = 0;
    }
    apply_active_modem_to_ui();
}

static lv_timer_t *modem_advance_timer = NULL;

static void schedule_modem_advance(void);

static void cancel_modem_advance_timer(void)
{
    if (modem_advance_timer != NULL)
    {
        lv_timer_delete(modem_advance_timer);
        modem_advance_timer = NULL;
    }
}

static void modem_advance_timer_cb(lv_timer_t *timer)
{
    (void)timer;
    modem_advance_timer = NULL;
    if (modem_count <= 0)
    {
        _ui_screen_change(&ui_SystemStatus, LV_SCR_LOAD_ANIM_MOVE_TOP, 200, 0, &ui_SystemStatus_screen_init);
        return;
    }
    if (active_modem_index + 1 < modem_count)
    {
        active_modem_index++;
        apply_active_modem_to_ui();
        schedule_modem_advance();
        return;
    }
    _ui_screen_change(&ui_SystemStatus, LV_SCR_LOAD_ANIM_MOVE_TOP, 200, 0, &ui_SystemStatus_screen_init);
}

static void schedule_modem_advance(void)
{
    cancel_modem_advance_timer();
    modem_advance_timer = lv_timer_create(modem_advance_timer_cb, PAGE_HOLD_MS, NULL);
    if (modem_advance_timer != NULL)
    {
        lv_timer_set_repeat_count(modem_advance_timer, 1);
    }
}

void xgp_ui_event_Splash(void)
{
    cancel_modem_advance_timer();
    update_page_labels();
    _ui_screen_change(&ui_SystemStatus, LV_SCR_LOAD_ANIM_FADE_ON, 500, PAGE_HOLD_MS, &ui_SystemStatus_screen_init);
}

void xgp_ui_event_SystemStatus(void)
{
    cancel_modem_advance_timer();
    update_page_labels();
    _ui_screen_change(&ui_NetworkInfo, LV_SCR_LOAD_ANIM_MOVE_TOP, 200, PAGE_HOLD_MS, &ui_NetworkInfo_screen_init);
}

void xgp_ui_event_NetworkInfo(void)
{
    cancel_modem_advance_timer();
    update_page_labels();
    if (modem_count > 0)
    {
        active_modem_index = 0;
        apply_active_modem_to_ui();
        _ui_screen_change(&ui_ModemInfo, LV_SCR_LOAD_ANIM_MOVE_TOP, 200, PAGE_HOLD_MS, &ui_ModemInfo_screen_init);
    }
    else
    {
        _ui_screen_change(&ui_SystemStatus, LV_SCR_LOAD_ANIM_MOVE_TOP, 200, PAGE_HOLD_MS, &ui_SystemStatus_screen_init);
    }
}

void xgp_ui_event_ModemInfo(void)
{
    cancel_modem_advance_timer();
    if (modem_count <= 0)
    {
        _ui_screen_change(&ui_SystemStatus, LV_SCR_LOAD_ANIM_MOVE_TOP, 200, 0, &ui_SystemStatus_screen_init);
        return;
    }
    if (active_modem_index < 0 || active_modem_index >= modem_count)
    {
        active_modem_index = 0;
    }
    apply_active_modem_to_ui();
    schedule_modem_advance();
}

static void init_memory_total(void)
{
    long pages = sysconf(_SC_PHYS_PAGES);
    long page_size = sysconf(_SC_PAGE_SIZE);
    memory_total_bytes = (pages > 0 && page_size > 0) ? pages * page_size : 0;
    format_memory_size(memory_total_bytes, buf_memory_total_bytes);
}

static void update_screen_data(void)
{
    if (ui_valLoadAvg != NULL)
    {
        char tmp_load_avg[DEFAULT_VALUE_SIZE];
        float avg_1, avg_5, avg_15;
        read_file_to_string(tmp_load_avg, sizeof(tmp_load_avg), "/proc/loadavg");
        if (sscanf(tmp_load_avg, "%f %f %f", &avg_1, &avg_5, &avg_15) != 3)
        {
            strcpy(buf_load_avg, UNKNOWN_VALUE_REPLACE_STRING);
        }
        else
        {
            snprintf(buf_load_avg, sizeof(buf_load_avg), "%.2f / %.2f / %.2f", avg_1, avg_5, avg_15);
        }
        lv_label_set_text(ui_valLoadAvg, buf_load_avg);
    }
    if (ui_valMemory != NULL)
    {
        FILE *fp = fopen("/proc/meminfo", "r");
        if (fp)
        {
            unsigned long memory_free_bytes = 0;
            char line[256];
            while (fgets(line, sizeof(line), fp))
            {
                if (strstr(line, "MemFree:"))
                {
                    sscanf(line, "MemFree: %lu kB", &memory_free_bytes);
                    memory_free_bytes *= 1024;
                    break;
                }
            }
            unsigned long memory_used_bytes = memory_total_bytes - memory_free_bytes;
            double usage_percent = (double)memory_used_bytes / memory_total_bytes * 100;
            char buf_used_str[32];
            format_memory_size(memory_used_bytes, buf_used_str);
            snprintf(buf_memory, sizeof(buf_memory), "%s / %s (%.0f%%)",
                     buf_used_str, buf_memory_total_bytes, usage_percent);
            lv_label_set_text(ui_valMemory, buf_memory);
        }
        else
        {
            lv_label_set_text(ui_valMemory, UNKNOWN_VALUE_REPLACE_STRING);
        }

        fclose(fp);
    }
    if (ui_valUptime != NULL)
    {
        struct sysinfo info;
        if (sysinfo(&info) == 0)
        {
            long uptime = info.uptime;
            int days = uptime / (24 * 3600);
            uptime %= (24 * 3600);
            int hours = uptime / 3600;
            uptime %= 3600;
            int minutes = uptime / 60;
            int seconds = uptime % 60;
            snprintf(buf_uptime, DEFAULT_VALUE_SIZE, "%d 天 %d 小时 %d 分 %d 秒",
                     days, hours, minutes, seconds);
            lv_label_set_text(ui_valUptime, buf_uptime);
        }
        else
        {
            lv_label_set_text(ui_valUptime, UNKNOWN_VALUE_REPLACE_STRING);
        }
    }
    if (ui_valLocalTime != NULL)
    {
        time_t raw_time;
        struct tm *time_info;
        time(&raw_time);
        time_info = localtime(&raw_time);
        strftime(buf_local_time, sizeof(buf_local_time), "%Y-%m-%d %H:%M:%S", time_info);
        lv_label_set_text(ui_valLocalTime, buf_local_time);
    }
    if (ui_valModemIp != NULL)
    {
        if (get_first_wwan_ipv4_address(buf_modem_ip, sizeof(buf_modem_ip)) == 0)
        {
            lv_label_set_text(ui_valModemIp, buf_modem_ip);
        }
        else
        {
            lv_label_set_text(ui_valModemIp, UNKNOWN_IP_REPLACE_STRING);
        }
    }
    if (ui_valWanIp != NULL)
    {
        if (get_interface_ipv4_address("eth1", buf_wan_ip, sizeof(buf_wan_ip)) == 0)
        {
            lv_label_set_text(ui_valWanIp, buf_wan_ip);
        }
        else
        {
            lv_label_set_text(ui_valWanIp, UNKNOWN_IP_REPLACE_STRING);
        }
    }
    if (ui_valLanIp != NULL)
    {
        if (get_interface_ipv4_address("br-lan", buf_lan_ip, sizeof(buf_lan_ip)) == 0)
        {
            lv_label_set_text(ui_valLanIp, buf_lan_ip);
        }
        else
        {
            lv_label_set_text(ui_valLanIp, UNKNOWN_IP_REPLACE_STRING);
        }
    }
    if (ui_valActiveConnect != NULL)
    {
        snprintf(buf_active_connect, DEFAULT_VALUE_SIZE, "%d", get_nf_conntrack_count());
        lv_label_set_text(ui_valActiveConnect, buf_active_connect);
    }
    if (ui_valArpCount != NULL)
    {
        snprintf(buf_arp_count, DEFAULT_VALUE_SIZE, "%d", count_arp_online());
        lv_label_set_text(ui_valArpCount, buf_arp_count);
    }
}

int main(void)
{
    lv_init();

    /*Linux display device init*/
    lv_linux_disp_init();

    ui_init();
    /*Handle LVGL tasks*/
    init_memory_total();
    parse_modem_info();
    while (1)
    {
        lv_timer_handler();
        usleep(5000);
        update_screen_data_time_counter++;
        if (update_screen_data_time_counter >= 200)
        {
            update_screen_data_time_counter = 0;
            update_modem_data_time_counter += 1;
            update_screen_data();
        }
        if (update_modem_data_time_counter >= 30)
        {
            update_modem_data_time_counter = 0;
            parse_modem_info();
        }
    }

    return 0;
}
