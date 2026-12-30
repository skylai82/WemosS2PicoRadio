/*
  Very Cube Internet Radio - 精简修正版

  Board: esp32 by Espressif Systems 3.0.0 (ESP32-S2, Wemos S2 Pico)
  Libraries:
    ESP32-audioI2S  v3.0.13   https://github.com/schreibfaul1/ESP32-audioI2S
    U8g2                      https://github.com/olikraus/u8g2
    Adafruit AHTX0  2.0.6 (+ Adafruit BusIO)
  不再需要: WiFiManager / WiFiMulti / ESPmDNS / ArduinoHttpClient / Arduino_JSON /
            esp32-http-update(第三方) / Vector

  Arduino IDE 选项:
    USB CDC on boot : Enable   (开发时用 USB 串口调试)
    USB DFU on boot : Disable
    PSRAM           : Enable
    Core Debug Level: None     (能省几十 KB)
    Partition Scheme: 请选带 OTA 的方案;只要 app 槽放得下即可
                      (Minimal SPIFFS 1.9MB APP with OTA 或 RainMaker)

  按键组合:
    开机同时按 4 个键        : 清除所有已保存 WiFi
    开机同时按 PREV + NEXT   : 强制进入配网(热点 VeryCubeWiFi, 浏览器打开 192.168.4.1)
    开机同时按 VOL+ 和 VOL-  : OTA 更新固件
    运行中同时按 VOL+ 和 VOL-: 进入/退出自动音量(跟随 WiFi 信号)

  播放列表可选单台增益(dB): #EXTINF:-1 gain="+6",电台名   (gain 写在逗号前;没写就不变)
  备用网址: 电台网址下面可再写几行网址,主网址连不上/断流时依次换下一条
  内存保护: 内部 RAM 最大连续块 < 6KB 超过 5 秒 -> 自动重启并跳到下一台(防卡死)
*/

#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Audio.h>
#include <Preferences.h>
#include <vector>
#include <HTTPClient.h>
#include <HTTPUpdate.h>
#include <WiFiClientSecure.h>
#include <Adafruit_AHTX0.h>

#include <U8g2lib.h>
#ifdef U8X8_HAVE_HW_SPI
#include <SPI.h>
#endif
#ifdef U8X8_HAVE_HW_I2C
#include <Wire.h>
#endif
#define U8G2_USE_LARGE_FONTS
#include "u8g2_font.h"  // 字库,字体名 u8g2_font_unifont

#include <time.h>
#include <sntp.h>
#include <esp_system.h>

Adafruit_AHTX0 aht;
// Audio 对象延后到播放列表下载完才创建: TLS 握手需要大块内存,
// 而 Audio 库会占用大量内部内存(之前的 -32512 就是内存分配失败)
Audio* pAudio = nullptr;
#define audio (*pAudio)
Preferences preferences;

const char* playlistURL = "https://raw.githubusercontent.com/skylai82/WemosS2PicoRadio/main/CubeRadioPlaylist.m3u8";
const char* otaURL = "https://raw.githubusercontent.com/skylai82/WemosS2PicoRadio/refs/heads/main/CubeRadioPlaylist.ino.bin";

// ---- 内置备用播放列表(网络下载失败时使用) ----
const char FALLBACK_PLAYLIST[] PROGMEM = R"PL(
#EXTINF:-1, MyFM Radio
http://stream-eu-a.rcs.revma.com/hc3unrtbv4uvv?playlist.m3u8
#EXTINF:-1, Melody FM
http://stream-eu-a.rcs.revma.com/2u1n6dtbv4uvv?playlist.m3u8
#EXTINF:-1, GoXuan FM
http://stream-eu-a.rcs.revma.com/xt9nhzsbv4uvv?playlist.m3u8
#EXTINF:-1, Eight FM
http://stream-eu-a.rcs.revma.com/qp0xrd9mtd3vv?playlist.m3u8
#EXTINF:-1, 988 FM
http://22273.live.streamtheworld.com/988_FMAAC.aac
#EXTINF:-1, Ai FM (爱FM)
http://playerservices.streamtheworld.com/api/livestream-redirect/AI_FMAAC.aac
#EXTINF:-1, SG UFM1003
http://22243.live.streamtheworld.com/UFM_1003AAC.aac
#EXTINF:-1, SG Hao FM
http://playerservices.streamtheworld.com/api/livestream-redirect/HAO_963AAC.aac
#EXTINF:-1, SG Yes933
http://22403.live.streamtheworld.com/YES933_PREM.aac
#EXTINF:-1, SG Love972
http://22403.live.streamtheworld.com/LOVE972FM_PREM.aac
#EXTINF:-1, SG 883Jia FM
http://playerservices.streamtheworld.com/api/livestream-redirect/883JIAAAC.aac
#EXTINF:-1, SG Capital
http://28453.live.streamtheworld.com/CAPITAL958FM_PREM.aac
#EXTINF:-1, Syok KBS WORLD
http://stream-eu-a.rcs.revma.com/a425s9z711uvv?playlist.m3u8
#EXTINF:-1, Syok Gold
http://stream-eu-a.rcs.revma.com/fxq2n9tbv4uvv?playlist.m3u8
#EXTINF:-1, SyokOpusClassic
http://stream-eu-a.rcs.revma.com/aqvp4yvbv4uvv?playlist.m3u8
#EXTINF:-1, Syok ClassicRock
http://stream-eu-a.rcs.revma.com/fk3507vbv4uvv?playlist.m3u8
#EXTINF:-1, Syok Jazz
http://stream-eu-a.rcs.revma.com/c718dfvbv4uvv?playlist.m3u8
#EXTINF:-1, Kenyalang Srwk
http://stream-eu-a.rcs.revma.com/qyg9zmvbv4uvv?playlist.m3u8
#EXTINF:-1, Bayu Sabah
http://stream-eu-a.rcs.revma.com/c718dfvbv4uvv?playlist.m3u8
#EXTINF:-1, India Beat Hindi
http://stream-eu-a.rcs.revma.com/hrcdg9ubv4uvv?playlist.m3u8
#EXTINF:-1, Osai(Hindi)
http://stream-eu-a.rcs.revma.com/60s783vbv4uvv?playlist.m3u8
#EXTINF:-1, Raaga(Hindi)
http://stream-eu-a.rcs.revma.com/1ut6qwtbv4uvv?playlist.m3u8
#EXTINF:-1, SG Class FM
http://playerservices.streamtheworld.com/api/livestream-redirect/CLASS95AAC.aac
#EXTINF:-1, SG Gold FM
http://playerservices.streamtheworld.com/api/livestream-redirect/GOLD905AAC.aac
#EXTINF:-1, SG Warna FM
http://playerservices.streamtheworld.com/api/livestream-redirect/WARNA942FMAAC.aac
#EXTINF:-1, Radio Klasik
http://playerservices.streamtheworld.com/api/livestream-redirect/RADIO_KLASIKAAC_SC
#EXTINF:-1, Asyik FM
https://playerservices.streamtheworld.com/api/livestream-redirect/ASYIK_FMAAC.aac
#EXTINF:-1, SG CNA
http://22893.live.streamtheworld.com/938NOW_PREM.aac
#EXTINF:-1, Hitz FM
http://stream-eu-a.rcs.revma.com/488kt4sbv4uvv?playlist.m3u8
#EXTINF:-1, Lite FM
http://stream-eu-a.rcs.revma.com/bn4ex8sbv4uvv?playlist.m3u8
#EXTINF:-1, Mix FM
http://stream-eu-a.rcs.revma.com/v5pq3htbv4uvv?playlist.m3u8
#EXTINF:-1, Fly FM
http://stream-eu-a.rcs.revma.com/q17aka9mtd3vv?playlist.m3u8
#EXTINF:-1, Traxx FM
http://22253.live.streamtheworld.com/TRAXX_FMAAC.aac
#EXTINF:-1, Best FM
http://22273.live.streamtheworld.com:80/BFMAAC.aac
#EXTINF:-1, ERA FM
http://stream-eu-a.rcs.revma.com/crec9cmbv4uvv?playlist.m3u8
#EXTINF:-1, ERA Sabah
http://stream-eu-a.rcs.revma.com/4p3nqmmbv4uvv?playlist.m3u8
#EXTINF:-1, ERA Sarawak
http://stream-eu-a.rcs.revma.com/bkqfqkrbv4uvv?playlist.m3u8
#EXTINF:-1, Suria FM
https://playerservices.streamtheworld.com/api/livestream-redirect/SURIA_FMAAC.aac
#EXTINF:-1, Sinar FM
http://stream-eu-a.rcs.revma.com/azatk0tbv4uvv?playlist.m3u8
#EXTINF:-1, Hot FM
http://stream-eu-a.rcs.revma.com/drakdf8mtd3vv?playlist.m3u8
#EXTINF:-1, Kool FM
http://stream-eu-a.rcs.revma.com/3930238mtd3vv?playlist.m3u8
#EXTINF:-1, Nasional FM
https://22253.live.streamtheworld.com/NASIONAL_FMAAC.aac
#EXTINF:-1, Manis FM
http://stream-eu-a.rcs.revma.com/nzgauqq1v7zuv?playlist.m3u8
#EXTINF:-1, Mutiara FM
http://playerservices.streamtheworld.com/api/livestream-redirect/MUTIARA_FMAAC.aac
#EXTINF:-1, Selagor FM
https://playerservices.streamtheworld.com/api/livestream-redirect/SELANGOR_FMAAC.aac
#EXTINF:-1, KL FM
http://28103.live.streamtheworld.com/KL_FMAAC.aac
#EXTINF:-1, RTM Negeri FM
http://playerservices.streamtheworld.com/api/livestream-redirect/NEGERI_FMAAC.aac
#EXTINF:-1, Melacca FM
http://28093.live.streamtheworld.com/MELAKA_FMAAC.aac
#EXTINF:-1, Pahang FM
http://28093.live.streamtheworld.com/PAHANG_FMAAC.aac
#EXTINF:-1, Kelantan FM
http://playerservices.streamtheworld.com/api/livestream-redirect/KELANTAN_FMAAC_SC
#EXTINF:-1, Johor FM
http://22243.live.streamtheworld.com/JOHOR_FMAAC.aac
#EXTINF:-1, Perak FM
http://playerservices.streamtheworld.com/api/livestream-redirect/PERAK_FMAAC.aac
#EXTINF:-1, Kedah FM
http://22273.live.streamtheworld.com/KEDAH_FMAAC.aac
#EXTINF:-1, Langkawi FM
http://28103.live.streamtheworld.com/LANGKAWI_FMAAC.aac
#EXTINF:-1, Perlis FM
http://28093.live.streamtheworld.com/PERLIS_FMAAC.aac
#EXTINF:-1, RTM Sabah
http://28103.live.streamtheworld.com/SABAH_FMAAC.aac
#EXTINF:-1, SANDAKAN FM
http://22273.live.streamtheworld.com/SANDAKAN_FMAAC.aac
#EXTINF:-1, Bangkok EFM
https://rsas.bkk.fm/aac32bangkok
#EXTINF:-1, Indo Aksi Medan
http://live.gbibrahrang.com:8000/stream
#EXTINF:-1, Indo Delta FM
http://stream.rcs.revma.com/k02rmq48kxcwv
#EXTINF:-1,Indo Prambors FM
https://stream.rcs.revma.com/h77wwp48kxcwv
#EXTINF:-1,Indo KIS FM
https://radio.garden/api/ara/content/listen/ZzfF5N0X/channel.mp3
#EXTINF:-1, Genting V FM
http://live.gbibrahrang.com:8000/stream
#EXTINF:-1, 365 Xmas
http://radio1.streamserver.link/radio/8090/mcr-aac
)PL";

// 电台列表存放在 PSRAM 的紧凑缓冲区(省下约 10KB 内部 RAM,留给音频缓冲)
struct StrList {
  char* buf = nullptr;
  size_t used = 0, cap = 0;
  uint32_t* off = nullptr;
  size_t n = 0, ocap = 0;
  static void* grow(void* p, size_t sz) {
    void* q = heap_caps_realloc(p, sz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!q) q = heap_caps_realloc(p, sz, MALLOC_CAP_8BIT);
    return q;
  }
  void clear() { used = 0; n = 0; }
  bool empty() const { return n == 0; }
  size_t size() const { return n; }
  void push_back(const String& s) {
    size_t need = used + s.length() + 1;
    if (need > cap) {
      size_t nc = cap ? cap : 2048;
      while (nc < need) nc *= 2;
      char* nb = (char*)grow(buf, nc);
      if (!nb) return;
      buf = nb; cap = nc;
    }
    if (n + 1 > ocap) {
      size_t no = ocap ? ocap * 2 : 128;
      uint32_t* nf = (uint32_t*)grow(off, no * sizeof(uint32_t));
      if (!nf) return;
      off = nf; ocap = no;
    }
    memcpy(buf + used, s.c_str(), s.length() + 1);
    off[n++] = used;
    used = need;
  }
  String operator[](size_t i) const { return String(buf + off[i]); }
};
StrList songTitles;  // 电台标题
StrList songURLs;    // 电台 URL(主网址)
StrList songAlts;    // 备用网址:每台一条记录,多个备用用 \n 分隔,没有就是空字符串
int currentSongIndex = 0;
String currentSongTitle = "";
int volume = 10;
bool usingFallback = false;  // 播放列表下载失败,只用上次的电台
bool firstRun = true;
bool ahtOK = false;
int retryNullTitle = 0;

#define I2S_DOUT 33
#define I2S_BCLK 35
#define I2S_LRC 37
#define SD_MODE 16
#define NEXT_BUTTON_PIN 3
#define PREV_BUTTON_PIN 5
#define VOLUME_UP_PIN 7
#define VOLUME_DOWN_PIN 9
#define INFO_BUTTON_PIN 0  // 按键对地 = 显示当前 歌手 - 歌名。GPIO0 即板上 BOOT 键;开机时不要按住它(会进下载模式)
#define I2C_SDA 11
#define I2C_SCL 12
// Wemos PICO pin18 for Display Reset,
// Wemos Mini Booster pin 18 for MAX audio booster
// MAX98357 Gain Selection (GAIN_SLOT):
//   GND via 100k = 15dB | GND = 12dB | unconnected = 9dB | VDD = 6dB | VDD via 100k = 3dB
#define OLED_RST 18
#define LED_status 15

#define U8X8_PIN_NONE -1
U8G2_SSD1306_128X32_UNIVISION_F_HW_I2C u8g2(U8G2_R0, /* reset=*/U8X8_PIN_NONE, I2C_SCL, I2C_SDA);

const char* ntpServer1 = "pool.ntp.org";
const char* ntpServer2 = "time.nist.gov";
const long gmtOffset_sec = 28800;  // 马来西亚 UTC+8
const int daylightOffset_sec = 0;

unsigned long previousMillis = 0;
const long interval = 30 * 1000;  // 每 30 秒刷新一次画面
unsigned long lastWifiTry = 0;
unsigned long lastStreamTry = 0;
unsigned long lastVolumeChangeTime = 0;
const int VOLUME_CHANGE_DELAY = 180;

const int maxNetworks = 5;
String wifiSSIDs[maxNetworks];
String wifiPass[maxNetworks];

//////////////////////////////////// 显示工具 ////////////////////////////////////

// ---- 歌手/歌名 过长时向左滚动 ----
const int SCROLL_GAP = 24;           // 首尾相接时的空白像素
const unsigned long SCROLL_STEP_MS = 100;  // 放慢刷新,减少 I2C 占用,避免拖慢 audio.loop()
const unsigned long SCROLL_START_PAUSE = 1500;  // 开始滚动前先停 1.5 秒让人看清开头
bool scrollActive = false;
String scrollL1, scrollL2;
int scrollW1 = 0, scrollW2 = 0;
int scrollOff1 = 0, scrollOff2 = 0;
unsigned long scrollLast = 0;
unsigned long scrollPauseUntil = 0;
String lastArtist, lastSong;   // 最近一次解析出的 歌手 / 歌名
bool songView = false;          // true: 按过 INFO 键,30 秒刷新时继续显示 歌手 - 歌名(换台就取消)
bool offlineMode = false;       // true: WiFi 断线画面
int offlineTries = 0;
bool stationMode = false;  // true: 只有第一行(电台名)滚动,第二行固定显示 Vol 和时间

// ---- 广告静音: 电台把广告直接混在音频流里,没法真正跳过,只能在广告期间静音 ----
const bool AD_MUTE = false;                      // 不想静音广告就改成 false
const unsigned long AD_MUTE_MAX_MS = 90000;     // 最长静音 90 秒,防止一直没声音
bool adMuted = false;  
unsigned long adMuteStart = 0;

// ---- 单台增益: 播放列表 #EXTINF:-1 gain="+6",电台名 ----
// 没写 gain 的电台完全不变(21 级音量,和以前一样);写了才改用 100 级细分音量换算。
std::vector<int16_t> songGain10;   // 每台增益,单位 0.1 dB,与 songTitles 一一对应

float stationGainDb() {
  if (currentSongIndex < 0 || currentSongIndex >= (int)songGain10.size()) return 0;
  return songGain10[currentSongIndex] / 10.0f;
}
// base: 0..21 的音量。库的音量曲线是 (v/steps)^2,所以 dB -> 倍率 10^(g/40)
void applyVolume(int base) {
  float g = stationGainDb();
  if (g == 0) {
    audio.setVolumeSteps(21);
    audio.setVolume(base);
    return;
  }
  audio.setVolumeSteps(100);
  if (base <= 0) { audio.setVolume(0); return; }
  float v = 100.0f * base / 21.0f * powf(10.0f, g / 40.0f);
  audio.setVolume((uint8_t)constrain((int)lroundf(v), 0, 100));
}

void restoreFromAd() {
  if (!adMuted) return;
  adMuted = false;
  applyVolume(volume);
  Serial.println(F("Ad ended: volume restored"));
}

void show2(const String& l1, const String& l2) {
  scrollActive = false;
  stationMode = false;  // 任何其他画面都会停止滚动
  u8g2.clearBuffer();
  u8g2.setCursor(0, 14);
  u8g2.print(l1);
  u8g2.setCursor(0, 30);
  u8g2.print(l2);
  u8g2.sendBuffer();
}

void drawScrollLine(const String& s, int w, int off, int y) {
  if (w <= 128) {
    u8g2.drawUTF8(0, y, s.c_str());
  } else {
    int x = -off;
    u8g2.drawUTF8(x, y, s.c_str());
    u8g2.drawUTF8(x + w + SCROLL_GAP, y, s.c_str());  // 接在后面,实现循环
  }
}

void drawClock() {  // 只画不打印串口,滚动时每帧都会调用
  struct tm ti;
  if (!getLocalTime(&ti, 0)) return;
  char ts[20];
  strftime(ts, sizeof(ts), "%I:%M %p", &ti);
  u8g2.setCursor(65, 30);
  u8g2.print(ts);
}

void drawScroll() {
  u8g2.clearBuffer();
  drawScrollLine(scrollL1, scrollW1, scrollOff1, 14);
  if (stationMode) {
    u8g2.setCursor(0, 30);
    u8g2.print("Vol:");
    u8g2.print(volume);
    drawClock();
  } else {
    drawScrollLine(scrollL2, scrollW2, scrollOff2, 30);
  }
  u8g2.sendBuffer();
}

// 显示两行;任何一行超过屏幕宽度就自动滚动
void showScrolling(const String& l1, const String& l2) {
  stationMode = false;
  scrollL1 = l1;
  scrollL2 = l2;
  scrollW1 = u8g2.getUTF8Width(l1.c_str());
  scrollW2 = u8g2.getUTF8Width(l2.c_str());
  scrollOff1 = scrollOff2 = 0;
  scrollPauseUntil = millis() + SCROLL_START_PAUSE;
  scrollLast = millis();
  scrollActive = (scrollW1 > 128 || scrollW2 > 128);
  drawScroll();
}

// 在 loop() 里不停调用,到点才刷新一帧
void scrollTick() {
  if (!scrollActive) return;
  unsigned long now = millis();
  if (now < scrollPauseUntil || now - scrollLast < SCROLL_STEP_MS) return;
  scrollLast = now;

  bool wrapped = false;
  if (scrollW1 > 128) {
    scrollOff1 += 2;
    if (scrollOff1 >= scrollW1 + SCROLL_GAP) {
      scrollOff1 = 0;
      wrapped = true;
    }
  }
  if (scrollW2 > 128) {
    scrollOff2 += 2;
    if (scrollOff2 >= scrollW2 + SCROLL_GAP) {
      scrollOff2 = 0;
      wrapped = true;
    }
  }
  if (wrapped) scrollPauseUntil = now + SCROLL_START_PAUSE;  // 回到开头时再停一下
  drawScroll();
}

void printLocalTime() {
  struct tm timeinfo;
  if (!getLocalTime(&timeinfo)) {
    Serial.println(F("No time available (yet)"));
    return;
  }
  char timeStr[20];
  strftime(timeStr, sizeof(timeStr), "%I:%M %p", &timeinfo);
  u8g2.setCursor(65, 30);
  u8g2.print(timeStr);
  Serial.println(timeStr);
}

void timeavailable(struct timeval* t) {
  Serial.println(F("Got time adjustment from NTP!"));
  printLocalTime();
}

// 显示 电台名 / 音量 / 时间
void showCHVL() {
  if (songTitles.empty() || currentSongIndex < 0 || currentSongIndex >= (int)songTitles.size()) return;
  Serial.println("Now playing: " + songTitles[currentSongIndex]);
  Serial.println(songURLs[currentSongIndex]);
  Serial.println("Volume: " + String(volume));
  printLocalTime();  // 仅用于串口输出时间
  bool sameTitle = stationMode && scrollActive && scrollL1 == currentSongTitle;
  stationMode = true;
  scrollL1 = currentSongTitle;
  scrollL2 = "";
  scrollW1 = u8g2.getUTF8Width(scrollL1.c_str());
  scrollW2 = 0;
  scrollActive = (scrollW1 > 128);
  if (!sameTitle) {  // 30 秒定时刷新时,同一个电台不要让滚动回到开头
    scrollOff1 = 0;
    scrollPauseUntil = millis() + SCROLL_START_PAUSE;
    scrollLast = millis();
  }
  drawScroll();
}

// 显示 歌手 - 歌名;同一首歌重复调用(30 秒刷新)时不让滚动回到开头
void showSongView() {
  if (!stationMode && scrollL1 == lastArtist && scrollL2 == lastSong) {
    drawScroll();
  } else {
    showScrolling(lastArtist, lastSong);
  }
}

// INFO 键: 显示当前/刚刚的 歌手 - 歌名,直到换台
void infoButton() {
  static bool wasDown = false;
  bool down = (digitalRead(INFO_BUTTON_PIN) == LOW);
  if (down && !wasDown) {
    wasDown = true;
    previousMillis = millis();  // 从现在起 30 秒后再刷新
    if (lastSong.length() > 0) {
      songView = true;
      showSongView();
    } else {
      show2("No song info", currentSongTitle);  // 这个电台还没有收到歌名
    }
  } else if (!down) {
    wasDown = false;
  }
}

// WiFi 断线画面: 第一行 日期,第二行 "WiFi.." 每 0.5 秒闪一次,时间位置照常显示
void drawOffline() {
  static bool lastPhase = false, first = true;
  bool phase = ((millis() / 500) % 2) == 0;
  if (!first && phase == lastPhase) return;  // 每 0.5 秒才重画一次
  first = false;
  lastPhase = phase;
  scrollActive = false;
  stationMode = false;
  u8g2.clearBuffer();
  struct tm ti;
  u8g2.setCursor(0, 14);
  if (getLocalTime(&ti, 0)) {
    char ds[20];
    strftime(ds, sizeof(ds), "%Y-%b-%d", &ti);
    u8g2.print(ds);
  } else {
    u8g2.print("----");
  }
  if (phase) {
    u8g2.setCursor(0, 30);
    u8g2.print("WiFi..");
  }
  drawClock();
  u8g2.sendBuffer();
}

//////////////////////////////////// AHT 温湿度 ////////////////////////////////////

bool readAHT(float& t, float& h) {
  if (!ahtOK) ahtOK = aht.begin();
  if (!ahtOK) return false;
  sensors_event_t he, te;
  aht.getEvent(&he, &te);
  t = te.temperature;
  h = he.relative_humidity;
  if (isnan(t) || isnan(h) || t < 1 || t > 85) return false;
  return true;
}

void drawHT(float h, float t) {
  u8g2.setCursor(0, 14);
  u8g2.print("H:");
  u8g2.print(h, 1);
  u8g2.print("%");
  u8g2.setCursor(64, 14);
  u8g2.print("T:");
  u8g2.print(t, 1);
  u8g2.print("'C");
}

//////////////////////////////////// OTA ////////////////////////////////////

void update_started() {
  Serial.println("Start update");
  show2("Release/放开", "Vol + & -");

  if (pAudio) {
    audio.connecttospeech("Start update new firmware", "en");
    while (audio.isRunning()) {
      audio.loop();
    }
  }

  for (uint8_t t = 5; t > 0; t--) {
    Serial.printf("[Countdown update] WAIT %d...\n", t);
    Serial.flush();
    show2("Countdown", "Update:" + String(t) + "...");
    delay(500);
  }
}

void update_progress(int cur, int total) {
  int percentage = (cur * 100) / total;
  Serial.printf("Updating %d%%...\n", percentage);
  show2("Updating", " " + String(percentage) + "%...");
}

void update_error(int err) {
  Serial.printf("CALLBACK: HTTP update fatal error code %d\n", err);
}

void update_finished() {
  Serial.println("CALLBACK: HTTP update process finished");
  show2("New Firmware ", "Update Done");

  if (pAudio) {
    audio.connecttospeech("New firmware update completed", "en");
    while (audio.isRunning()) {
      audio.loop();
    }
    audio.connecttospeech("Restart", "en");
    while (audio.isRunning()) {
      audio.loop();
    }
    audio.setVolume(0);
  }
  digitalWrite(SD_MODE, LOW);
  delay(500);
}

void performFirmwareUpdate() {
  httpUpdate.onStart(update_started);
  httpUpdate.onEnd(update_finished);
  httpUpdate.onProgress(update_progress);
  httpUpdate.onError(update_error);

  WiFiClientSecure client;
  client.setInsecure();  // 跳过证书验证

  t_httpUpdate_return ret = httpUpdate.update(client, otaURL);

  switch (ret) {
    case HTTP_UPDATE_FAILED:
      Serial.printf("HTTP_UPDATE_FAILED Error (%d): %s\n", httpUpdate.getLastError(), httpUpdate.getLastErrorString().c_str());
      show2("OTA FAILED", "Error " + String(httpUpdate.getLastError()));
      delay(2500);
      show2("OTA", httpUpdate.getLastErrorString());
      delay(2500);
      break;
    case HTTP_UPDATE_NO_UPDATES:
      Serial.println("HTTP_UPDATE_NO_UPDATES");
      show2("OTA", "No update");
      delay(2000);
      break;
    case HTTP_UPDATE_OK:
      Serial.println("HTTP_UPDATE_OK");
      break;
  }
}

//////////////////////////////////// WiFi 凭证存储 (最多 5 组) ////////////////////////////////////

// 把已保存的 WiFi 读到 wifiSSIDs / wifiPass,返回数量
int loadSavedWiFi() {
  int n = 0;
  preferences.begin("wifi-config", false);
  for (int i = 0; i < maxNetworks; i++) {
    String s = preferences.getString((String("ssid") + i).c_str(), "");
    if (s.length() == 0) continue;
    wifiSSIDs[n] = s;
    wifiPass[n] = preferences.getString((String("password") + i).c_str(), "");
    n++;
  }
  preferences.end();
  return n;
}

// 返回 true 表示有新增或更新
bool saveWiFiCredentials(const String& ssid, const String& pass) {
  if (ssid.length() == 0) return false;

  String ss[maxNetworks];
  String pp[maxNetworks];
  int emptySlot = -1;
  int sameSlot = -1;
  bool changed = true;

  preferences.begin("wifi-config", false);
  for (int i = 0; i < maxNetworks; i++) {
    ss[i] = preferences.getString((String("ssid") + i).c_str(), "");
    pp[i] = preferences.getString((String("password") + i).c_str(), "");
    if (ss[i].length() == 0 && emptySlot < 0) emptySlot = i;
    if (ss[i] == ssid) sameSlot = i;
  }

  if (sameSlot >= 0) {
    // 相同 SSID: 密码一样就不用写,不一样就更新密码
    if (pp[sameSlot] == pass) {
      changed = false;
    } else {
      preferences.putString((String("password") + sameSlot).c_str(), pass);
      Serial.println(F("WiFi password updated."));
    }
  } else if (emptySlot >= 0) {
    preferences.putString((String("ssid") + emptySlot).c_str(), ssid);
    preferences.putString((String("password") + emptySlot).c_str(), pass);
    Serial.printf("WiFi saved in slot %d.\n", emptySlot);
  } else {
    // 已满: 丢掉最旧的一组,其余前移,新的放最后
    for (int i = 0; i < maxNetworks - 1; i++) {
      preferences.putString((String("ssid") + i).c_str(), ss[i + 1]);
      preferences.putString((String("password") + i).c_str(), pp[i + 1]);
    }
    preferences.putString((String("ssid") + (maxNetworks - 1)).c_str(), ssid);
    preferences.putString((String("password") + (maxNetworks - 1)).c_str(), pass);
    Serial.println(F("WiFi list full. Oldest entry replaced."));
  }
  preferences.end();

  if (changed) show2("WiFi Saved!", ssid);
  return changed;
}

void resetWifi() {
  Serial.println(F("Restoring factory settings..."));
  show2("WiFi Reset", "Done");

  preferences.begin("wifi-config", false);
  preferences.clear();
  preferences.end();

  WiFi.mode(WIFI_STA);
  WiFi.disconnect(true, true);  // 同时清掉系统里残留的 WiFi 配置
  delay(1000);
  Serial.println(F("All WiFi credentials cleared."));
}

//////////////////////////////////// WiFi 连接 / 配网 ////////////////////////////////////

// 连接策略(开机快、也更人性化):
//   1) 先扫描一次,只试"已保存且现在搜得到"的 WiFi,搜不到的直接跳过,不再白等
//   2) 上次连上的那个优先(信号够用的话),其余按信号从强到弱
//   3) 全都连不上、而且有些保存的 WiFi 没搜到(可能是隐藏 SSID),才把它们也各试一次
//   密码错误或找不到网络时会提前放弃,不会等满超时
const int MIN_USABLE_RSSI = -80;  // 上次的 WiFi 信号低于这个值就不给优先权

// 尝试连接第 i 组已保存的 WiFi
bool tryConnectIndex(int i, uint32_t timeoutMs) {
  Serial.printf("Trying saved WiFi %d: %s\n", i, wifiSSIDs[i].c_str());
  show2("Connecting WiFi", wifiSSIDs[i]);

  WiFi.disconnect();
  WiFi.begin(wifiSSIDs[i].c_str(), wifiPass[i].c_str());

  unsigned long st = millis();
  while (millis() - st < timeoutMs) {
    wl_status_t s = WiFi.status();
    if (s == WL_CONNECTED) break;
    if (s == WL_CONNECT_FAILED || s == WL_NO_SSID_AVAIL) break;  // 密码错误 / 找不到,不用再等
    delay(100);
  }

  if (WiFi.status() == WL_CONNECTED) {
    WiFi.setAutoReconnect(true);
    preferences.begin("wifi-config", false);
    preferences.putString("last", wifiSSIDs[i]);  // 记住,下次优先
    preferences.end();
    Serial.print(F("WiFi connected, IP: "));
    Serial.println(WiFi.localIP());
    show2("WiFi Connected!", WiFi.localIP().toString());
    return true;
  }
  Serial.printf("Connection failed (status %d), %lu ms\n", (int)WiFi.status(), millis() - st);
  WiFi.disconnect();
  delay(200);
  return false;
}

bool connectSavedWiFi() {
  int n = loadSavedWiFi();
  if (n == 0) {
    Serial.println(F("No saved WiFi."));
    return false;
  }

  WiFi.mode(WIFI_STA);
  bool tried[maxNetworks] = { false };

  preferences.begin("wifi-config", true);
  String last = preferences.getString("last", "");
  preferences.end();

  // 1) 扫描一次
  show2("Scanning WiFi", "...");
  int found = WiFi.scanNetworks();
  if (found < 0) found = 0;

  int cand[maxNetworks];
  int rssi[maxNetworks];
  int cn = 0;
  for (int i = 0; i < n; i++) {
    int best = -1000;
    bool seen = false;
    for (int k = 0; k < found; k++) {
      if (WiFi.SSID(k) == wifiSSIDs[i] && WiFi.RSSI(k) > best) {
        best = WiFi.RSSI(k);
        seen = true;
      }
    }
    if (seen) {
      cand[cn] = i;
      rssi[cn] = best;
      Serial.printf("Saved WiFi in range: %s (%d dBm)%s\n", wifiSSIDs[i].c_str(), best, wifiSSIDs[i] == last ? " [last used]" : "");
      cn++;
    }
  }
  WiFi.scanDelete();

  // 2) 排序: 信号强的在前;上次连上且信号够用的放到最前面
  for (int a = 1; a < cn; a++) {
    int ci = cand[a], cr = rssi[a], b = a - 1;
    while (b >= 0 && rssi[b] < cr) {
      cand[b + 1] = cand[b];
      rssi[b + 1] = rssi[b];
      b--;
    }
    cand[b + 1] = ci;
    rssi[b + 1] = cr;
  }
  for (int a = 0; a < cn; a++) {
    if (wifiSSIDs[cand[a]] == last && rssi[a] >= MIN_USABLE_RSSI) {
      int ci = cand[a], cr = rssi[a];
      for (int b = a; b > 0; b--) {
        cand[b] = cand[b - 1];
        rssi[b] = rssi[b - 1];
      }
      cand[0] = ci;
      rssi[0] = cr;
      break;
    }
  }

  for (int a = 0; a < cn; a++) {
    tried[cand[a]] = true;
    if (tryConnectIndex(cand[a], 10000)) return true;
  }

  // 3) 没搜到的(可能是隐藏 SSID)各试一次,超时短一点
  for (int i = 0; i < n; i++) {
    if (tried[i]) continue;
    if (tryConnectIndex(i, 6000)) return true;
  }
  return false;
}

String htmlEscape(const String& s) {
  String o;
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '&') o += "&amp;";
    else if (c == '<') o += "&lt;";
    else if (c == '>') o += "&gt;";
    else if (c == '"') o += "&quot;";
    else o += c;
  }
  return o;
}

// 简易配网: 开热点 VeryCubeWiFi,手机连上后会自动弹出(或打开 192.168.4.1)
// 成功连上并保存返回 true;超时/失败返回 false
bool runConfigPortal(uint32_t timeoutMs) {
  Serial.println(F("Starting config portal..."));
  WiFi.disconnect(true);
  delay(200);
  WiFi.mode(WIFI_AP_STA);

  // 先扫描一次,做成下拉列表
  String opts;
  int n = WiFi.scanNetworks();
  for (int i = 0; i < n; i++) {
    String s = WiFi.SSID(i);
    if (s.length() == 0) continue;
    opts += "<option value=\"" + htmlEscape(s) + "\">" + htmlEscape(s) + " (" + String(WiFi.RSSI(i)) + ")</option>";
  }
  WiFi.scanDelete();

  WiFi.softAP("VeryCubeWiFi");
  delay(300);

  DNSServer dns;
  dns.start(53, "*", WiFi.softAPIP());
  WebServer server(80);

  String newSsid, newPass;
  bool got = false;

  server.on("/", HTTP_GET, [&]() {
    String page = F("<!DOCTYPE html><html><head><meta charset=utf-8>"
                    "<meta name=viewport content='width=device-width,initial-scale=1'>"
                    "<title>Very Cube WiFi</title></head><body><h3>Very Cube WiFi</h3>"
                    "<form method=POST action=/save>WiFi:<br><select name=s>");
    page += opts;
    page += F("</select><br>or SSID: <input name=m><br>Password:<br>"
              "<input name=p type=password><br><br><input type=submit value=Save></form></body></html>");
    server.send(200, "text/html", page);
  });

  server.on("/save", HTTP_POST, [&]() {
    newSsid = server.arg("m");
    if (newSsid.length() == 0) newSsid = server.arg("s");
    newPass = server.arg("p");
    got = newSsid.length() > 0;
    server.send(200, "text/html",
                got ? "<html><body>Saved. Connecting... Check the radio display.</body></html>"
                    : "<html><body>SSID is empty. Go back and retry.</body></html>");
  });

  server.onNotFound([&]() {
    server.sendHeader("Location", "http://192.168.4.1/");
    server.send(302, "text/plain", "");
  });

  server.begin();
  show2("WiFi Pairing", "AP:VeryCubeWiFi");

  unsigned long start = millis();
  while (!got && millis() - start < timeoutMs) {
    dns.processNextRequest();
    server.handleClient();
    delay(2);
  }
  delay(500);  // 让网页回应发完
  server.stop();
  dns.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);

  if (!got) {
    Serial.println(F("Config portal timeout."));
    show2("WiFi Failed!", "Retry Required");
    delay(1000);
    return false;
  }

  Serial.println("Connecting to: " + newSsid);
  show2("Connecting WiFi", newSsid);
  WiFi.begin(newSsid.c_str(), newPass.c_str());
  start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 20000) {
    delay(100);
  }

  if (WiFi.status() != WL_CONNECTED) {
    Serial.println(F("New WiFi connect failed."));
    show2("WiFi Failed!", "Wrong password?");
    delay(1500);
    return false;
  }

  WiFi.setAutoReconnect(true);
  saveWiFiCredentials(newSsid, newPass);
  Serial.print(F("WiFi connected, IP: "));
  Serial.println(WiFi.localIP());
  delay(800);
  show2("WiFi Connected!", WiFi.localIP().toString());
  return true;
}

// forcePortal=true 时跳过已保存的 WiFi,直接配网
bool wifiSetup(bool forcePortal) {
  if (!forcePortal && connectSavedWiFi()) return true;
  return runConfigPortal(180000);
}

//////////////////////////////////// 播放列表 ////////////////////////////////////

void parsePlaylist(const String& payload) {
  songTitles.clear();
  songURLs.clear();
  songGain10.clear();
  songAlts.clear();

  int pos = 0;
  while ((pos = payload.indexOf("#EXTINF", pos)) != -1) {
    int commaPos = payload.indexOf(',', pos);
    if (commaPos == -1) break;
    int eol = payload.indexOf('\n', commaPos);
    if (eol == -1) break;

    String title = payload.substring(commaPos + 1, eol);
    title.trim();

    // 逗号前的属性: gain="+6" / gain=-3.5 / gain="+10db"(没写就是 0,不改动)
    int16_t g10 = 0;
    String head = payload.substring(pos, commaPos);
    int gi = head.indexOf("gain=");
    if (gi >= 0) {
      int vs = gi + 5;
      if (vs < (int)head.length() && head[vs] == '"') vs++;
      g10 = (int16_t)lroundf(constrain(head.substring(vs).toFloat(), -30.0f, 30.0f) * 10);
    }

    int urlStart = eol + 1;
    int urlEnd = payload.indexOf('\n', urlStart);
    if (urlEnd == -1) urlEnd = payload.length();
    String url = payload.substring(urlStart, urlEnd);
    url.trim();

    // 主网址后面紧跟的、不以 # 开头的行 = 备用网址(主网址连不上时依次尝试)
    String alts = "";
    int scan = urlEnd;
    while (url.length() > 0 && url[0] != '#' && scan < (int)payload.length()) {
      int ls = scan + 1;
      int le = payload.indexOf('\n', ls);
      if (le == -1) le = payload.length();
      String ln = payload.substring(ls, le);
      ln.trim();
      if (ln.length() == 0) { scan = le; continue; }  // 空行跳过
      if (ln[0] == '#') break;                        // 下一台电台开始了
      if (alts.length()) alts += "\n";
      alts += ln;
      scan = le;
    }

    // 标题和 URL 必须成对,否则两个表会错位
    if (url.length() > 0 && url[0] != '#') {
      songTitles.push_back(title);
      songURLs.push_back(url);
      songAlts.push_back(alts);
      songGain10.push_back(g10);
      pos = scan > urlEnd ? scan : urlEnd;
    } else {
      pos = urlEnd;
    }
  }
}

// 解析域名。hostByName 偶尔会"成功"却给出 0.0.0.0(DNS 还没就绪),所以必须检查地址并重试
bool resolveHost(const String& host, IPAddress& ip) {
  for (int i = 0; i < 5; i++) {
    ip = IPAddress((uint32_t)0);
    bool r = WiFi.hostByName(host.c_str(), ip);
    if (r && (uint32_t)ip != 0) return true;
    Serial.printf("DNS try %d failed (ret %d, ip %s, dns %s)\n", i + 1, (int)r, ip.toString().c_str(), WiFi.dnsIP().toString().c_str());
    if (i == 1) {
      // 路由器给的 DNS 不可用,改用公共 DNS
      Serial.println(F("Switch to 8.8.8.8 / 1.1.1.1"));
      show2("DNS failed", "Try 8.8.8.8");
      WiFi.setDNS(IPAddress(8, 8, 8, 8), IPAddress(1, 1, 1, 1));
    }
    delay(700);
  }
  return false;
}

// 单次下载,分步检测: DNS -> TCP -> (TLS) -> HTTP。失败原因会显示在屏幕和串口
// playlistURL 以 http:// 开头时不走 TLS(可以放在自家 NAS 上)
bool fetchPlaylistOnce() {
  String url = playlistURL;
  bool useTLS = url.startsWith("https://");
  int st = url.indexOf("://") + 3;
  int pe = url.indexOf('/', st);
  String hp = (pe < 0) ? url.substring(st) : url.substring(st, pe);
  int colon = hp.indexOf(':');
  String host = (colon < 0) ? hp : hp.substring(0, colon);
  uint16_t port = (colon < 0) ? (useTLS ? 443 : 80) : (uint16_t)hp.substring(colon + 1).toInt();
  Serial.printf("Heap free %u, max block %u\n", ESP.getFreeHeap(), ESP.getMaxAllocHeap());

  // 1) DNS(带重试,并检查结果不是 0.0.0.0)
  IPAddress ip;
  if (!resolveHost(host, ip)) {
    Serial.println(F("DNS FAIL"));
    show2("DNS FAIL", "Check router");
    delay(1500);
    return false;
  }
  Serial.println("DNS OK: " + ip.toString());

  // 2) 先用普通 TCP 测试能不能连上
  {
    WiFiClient probe;
    if (!probe.connect(ip, port, 8000)) {
      Serial.printf("TCP %u FAIL\n", port);
      show2("TCP " + String(port) + " FAIL", ip.toString());
      delay(1500);
      return false;
    }
    probe.stop();
  }
  Serial.printf("TCP %u OK\n", port);

  // 3) HTTP(S)
  WiFiClient plain;
  WiFiClientSecure secure;
  secure.setInsecure();
  secure.setHandshakeTimeout(30);
  WiFiClient* cl = useTLS ? (WiFiClient*)&secure : &plain;

  HTTPClient http;
  http.setConnectTimeout(15000);
  http.setTimeout(15000);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);

  if (!http.begin(*cl, playlistURL)) {
    Serial.println(F("http.begin failed"));
    return false;
  }
  int code = http.GET();
  char tlsErr[100] = "";
  int tlsCode = useTLS ? secure.lastError(tlsErr, sizeof(tlsErr)) : 0;
  Serial.printf("HTTP %d (%s), TLS err %d: %s\n", code, code < 0 ? HTTPClient::errorToString(code).c_str() : "ok", tlsCode, tlsErr);
  Serial.printf("Heap after: free %u, max block %u\n", ESP.getFreeHeap(), ESP.getMaxAllocHeap());

  bool ok = false;
  if (code == HTTP_CODE_OK) {
    parsePlaylist(http.getString());
    Serial.printf("Parsed %d stations\n", (int)songURLs.size());
    ok = !songURLs.empty();
  } else {
    show2("HTTP FAIL", String(code) + " e" + String(tlsCode));
    delay(1500);
  }
  http.end();
  return ok;
}

// 最多尝试 5 次,成功返回 true
bool loadPlaylist() {
  show2("Loading...", "Playlist");

  for (int attempt = 1; attempt <= 5; attempt++) {
    if (WiFi.status() != WL_CONNECTED) {
      Serial.println(F("WiFi not connected. Reconnecting..."));
      connectSavedWiFi();
      if (WiFi.status() != WL_CONNECTED) {
        delay(1000);
        continue;
      }
    }
    Serial.printf("Playlist attempt %d, RSSI %d\n", attempt, WiFi.RSSI());
    if (fetchPlaylistOnce()) return true;
    delay(2000);
  }
  return false;
}

//////////////////////////////////// 在线字库 ////////////////////////////////////
// 开机时从 GitHub 下载最新字库(.bin)到 PSRAM,不需要文件系统分区。
// 下载或校验失败就继续用固件里内置的字库。
// .bin 由 h2bin.py 生成: 字库字节 + 4 字节 CRC32(小端)
const char* FONT_URL = "https://raw.githubusercontent.com/skylai82/WemosS2PicoRadio/refs/heads/main/chinese_font/u8g2_font.bin";
const size_t FONT_MAX = 262144;  // 最大 256KB
uint8_t* remoteFont = nullptr;

struct MemSink : public Stream {  // 让 HTTPClient 直接把内容写进缓冲区(会自动处理 chunked)
  uint8_t* b;
  size_t cap, n = 0;
  bool over = false;
  MemSink(uint8_t* buf, size_t c) : b(buf), cap(c) {}
  size_t write(uint8_t c) override { return write(&c, 1); }
  size_t write(const uint8_t* d, size_t len) override {
    if (n + len > cap) { over = true; return len; }
    memcpy(b + n, d, len);
    n += len;
    return len;
  }
  int available() override { return 0; }
  int read() override { return -1; }
  int peek() override { return -1; }
};

uint32_t crc32Calc(const uint8_t* d, size_t len) {  // 与 zlib / Python 的 crc32 一致
  uint32_t c = 0xFFFFFFFFu;
  for (size_t i = 0; i < len; i++) {
    c ^= d[i];
    for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
  }
  return ~c;
}

bool loadRemoteFont() {
  if (WiFi.status() != WL_CONNECTED || !psramFound()) return false;
  uint8_t* buf = (uint8_t*)heap_caps_malloc(FONT_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!buf) return false;
  show2("Loading font", "更新中文字体");

  for (int attempt = 1; attempt <= 2; attempt++) {
    WiFiClientSecure secure;
    secure.setInsecure();
    secure.setHandshakeTimeout(30);
    HTTPClient http;
    http.setConnectTimeout(10000);
    http.setTimeout(15000);
    http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
    if (!http.begin(secure, FONT_URL)) continue;
    int code = http.GET();
    if (code != HTTP_CODE_OK) {
      Serial.printf("Font HTTP %d (try %d)\n", code, attempt);
      http.end();
      delay(500);
      continue;
    }
    MemSink sink(buf, FONT_MAX);
    http.writeToStream(&sink);
    http.end();

    size_t n = sink.n;
    if (sink.over || n < 64) {
      Serial.printf("Font bad size %u\n", (unsigned)n);
      continue;
    }
    uint32_t stored = buf[n - 4] | (buf[n - 3] << 8) | (buf[n - 2] << 16) | ((uint32_t)buf[n - 1] << 24);
    uint32_t calc = crc32Calc(buf, n - 4);
    if (stored != calc) {
      Serial.printf("Font CRC mismatch (%08X vs %08X)\n", (unsigned)stored, (unsigned)calc);
      continue;
    }
    // U8g2 字库头: [0]=字形数 [1]=bbx_mode(0..2),头部共 23 字节
    if (n - 4 < 23 || buf[1] > 2) {
      Serial.println(F("Font header invalid"));
      continue;
    }
    remoteFont = buf;
    u8g2.setFont(remoteFont);
    Serial.printf("Font loaded from GitHub: %u bytes\n", (unsigned)(n - 4));
    return true;
  }
  heap_caps_free(buf);
  Serial.println(F("Font download failed, using built-in font"));
  return false;
}


//////////////////////////////////// 设置保存 ////////////////////////////////////

//////////////////////////////////// 低电量保护 ////////////////////////////////////
// 电池太低时,稳压后的 3.3V 撑不住 WiFi + 功放的瞬间电流,板子会掉电重启。
// 做法: 开机时记录"连续异常开机次数"(掉电/欠压复位才算),运行满 LB_STABLE_MS 才清零。
// 连续异常开机达到 LB_BOOT_LIMIT 次(= 重启四次之后)就不进入正常播放,
// 改为: 屏幕 0.5 秒闪烁提示 + 重复语音提示,直到按键或到次数后重试。
// 充电后: 按任意键重试正常开机(或设置 LB_AUTO_RETRY_MS 自动重试);稳定运行满 LB_STABLE_MS 才清零。
const int CPU_ACTIVE_MHZ = 240;  // 正常播放
const int CPU_SAVE_MHZ = 80;     // WiFi 断线、没在播放时的省电频率(有 WiFi 时最低 80)
const int LB_BOOT_LIMIT = 5;                 // 第 5 次连续异常开机就进入低电量模式
const unsigned long LB_STABLE_MS = 30000;    // 稳定运行 30 秒才算电池没问题,计数清零
const int LB_REPEATS = 2;                    // 语音只念这么多次,之后只闪屏
const unsigned long LB_AUTO_RETRY_MS = 0;    // 闪屏多久后自动重启重试;0 = 一直闪,直到按键
const char* LB_LINE1 = "Low Battery,";
const char* LB_LINE2 = "Please charging";
const char* LB_TTS = "Low Battery, Please charging";
bool bootCountCleared = false;
bool anyButtonDown();  // 前向声明(定义在后面)

void setBootCount(int n) {
  preferences.begin("RadioSettings", false);
  preferences.putInt("fastBoot", n);
  preferences.end();
}

// 开机早期调用: 更新并返回"连续异常开机次数"
int updateBootCount() {
  esp_reset_reason_t rr = esp_reset_reason();
  preferences.begin("RadioSettings", false);
  int n = preferences.getInt("fastBoot", 0);
  preferences.end();

  int nn = n;
  if (rr == ESP_RST_BROWNOUT || rr == ESP_RST_POWERON) nn = n + 1;  // 软件重启(OTA 等)不计数
  if (nn != n) setBootCount(nn);
  Serial.printf("Abnormal boot count: %d (reset reason %d)\n", nn, (int)rr);
  return nn;
}

void lbDraw(bool on) {
  u8g2.clearBuffer();
  if (on) {
    u8g2.setCursor(0, 14);
    u8g2.print(LB_LINE1);
    u8g2.setCursor(0, 30);
    u8g2.print(LB_LINE2);
  }
  u8g2.sendBuffer();
}

void lowBatteryMode() {  // 不会返回(结尾重启)
  Serial.println(F("LOW BATTERY MODE"));
  setCpuFrequencyMhz(CPU_ACTIVE_MHZ);  // 80MHz 解码会卡,所以保持 240
  lbDraw(true);            // 先显示提示,即使后面 WiFi 又导致掉电也能看到
  delay(1500);

  WiFi.persistent(false);
  WiFi.setHostname("VeryCube");
  bool wifiOK = connectSavedWiFi();
  if (wifiOK && !pAudio) {
    pAudio = new Audio();
    audio.setPinout(I2S_BCLK, I2S_LRC, I2S_DOUT);
    preferences.begin("RadioSettings", true);
    volume = constrain(preferences.getInt("lastVolume", 10), 0, 21);  // 跟随记忆的音量
    preferences.end();
    audio.setVolume(volume);
  }
  Serial.printf("LB: WiFi %s\n", wifiOK ? "OK" : "none (blink only)");

  int announced = 0;
  bool ttsActive = false, lastPhase = false, first = true;
  unsigned long ttsStart = 0, ttsEnd = millis();
  unsigned long lbStart = millis();
  while (true) {
    bool phase = ((millis() / 500) % 2) == 0;
    if (first || phase != lastPhase) {  // 0.5 秒闪烁
      first = false;
      lastPhase = phase;
      lbDraw(phase);
    }
    if (wifiOK) {
      audio.loop();
      if (!ttsActive && announced < LB_REPEATS && millis() - ttsEnd > 3000) {
        ttsActive = audio.connecttospeech(LB_TTS, "en");
        ttsStart = millis();
        announced++;
        if (!ttsActive) ttsEnd = millis();
      }
      if (ttsActive && (!audio.isRunning() || millis() - ttsStart > 8000)) {
        if (audio.isRunning()) audio.stopSong();
        ttsActive = false;
        ttsEnd = millis();
      }
    }
    if (anyButtonDown()) break;  // 按任意键: 结束提示,重试正常开机
    if (LB_AUTO_RETRY_MS > 0 && millis() - lbStart > LB_AUTO_RETRY_MS) break;
    delay(1);
  }

  setBootCount(0);  // 重试正常开机;如果电池确实还不行,会再次掉电重启并重新计数
  delay(200);
  ESP.restart();
  while (true) delay(1000);
}

void savePreferences() {
  if (songURLs.empty() || currentSongIndex >= (int)songURLs.size()) return;
  preferences.begin("RadioSettings", false);
  preferences.putInt("lastStation", currentSongIndex);
  preferences.putString("lastSongTitle", currentSongTitle);
  preferences.putInt("lastVolume", volume);
  preferences.putString("lastSongURL", songURLs[currentSongIndex]);
  preferences.end();
}

void loadLastStation() {
  preferences.begin("RadioSettings", false);
  currentSongIndex = preferences.getInt("lastStation", 0);
  volume = preferences.getInt("lastVolume", 10);
  preferences.end();
  if (currentSongIndex < 0 || currentSongIndex >= (int)songURLs.size()) currentSongIndex = 0;
  volume = constrain(volume, 0, 21);
  currentSongTitle = songTitles[currentSongIndex];
}

//////////////////////////////////// 播放控制 ////////////////////////////////////

// ---- 备用网址 ----
uint8_t altIdx = 0;                 // 0 = 主网址, 1.. = 第几个备用网址
unsigned long runSince = 0;         // 这次连接开始正常出声的时间
unsigned long lastRunSeen = 0;      // 最后一次看到 audio 在运行的时间
const unsigned long ALT_GOOD_MS = 30000;  // 正常播放超过 30 秒后才断线: 先重试主网址,不换备用

int stationURLCount(int idx) {
  if (idx < 0 || idx >= (int)songAlts.size()) return 1;
  String a = songAlts[idx];
  if (a.length() == 0) return 1;
  int c = 2;
  for (unsigned i = 0; i < a.length(); i++) if (a[i] == '\n') c++;
  return c;
}

String stationURL(int idx, uint8_t k) {
  if (k == 0 || idx < 0 || idx >= (int)songAlts.size()) return songURLs[idx];
  String a = songAlts[idx];
  int start = 0;
  for (uint8_t i = 1; i < k; i++) {
    int p = a.indexOf('\n', start);
    if (p < 0) return songURLs[idx];
    start = p + 1;
  }
  int e = a.indexOf('\n', start);
  String u = a.substring(start, e < 0 ? a.length() : e);
  return u.length() ? u : songURLs[idx];
}

// 断流后决定下次用哪个网址: 之前正常播过一阵 -> 先重试主网址; 否则换下一个(备用用完回到主网址)
void pickNextURL() {
  int n = stationURLCount(currentSongIndex);
  if (n <= 1) { altIdx = 0; return; }
  if (runSince && lastRunSeen - runSince >= ALT_GOOD_MS) altIdx = 0;
  else altIdx = (altIdx + 1) % n;
  Serial.printf("Stream failed -> try URL #%u of %d\n", (unsigned)altIdx, n);
}

// ---- 内存保护 ----
// 有的电台(例如 HE-AAC 流)解码时会吃掉几十 KB 内部 RAM,内存耗尽后 WiFi/音频的分配失败,整机卡死。
// 做法: 最大连续块低于 HEAP_MIN_BLOCK 超过 HEAP_LOW_MS,就保存状态并重启,不卡死。
// 如果是"播放中"持续低内存导致的重启,下次开机自动跳到下一台,避免在同一台上不停重启。
const uint32_t HEAP_MIN_BLOCK = 6000;
const unsigned long HEAP_LOW_MS = 5000;

void heapRestart(bool skipStation, const char* why) {
  Serial.printf("HEAP GUARD: %s (free %u, max block %u) -> restart\n", why, ESP.getFreeHeap(), ESP.getMaxAllocHeap());
  show2("Low Memory", "Restarting...");
  savePreferences();
  preferences.begin("RadioSettings", false);
  preferences.putBool("heapSkip", skipStation);
  preferences.end();
  delay(300);
  ESP.restart();
}

void heapGuard() {
  static unsigned long lowSince = 0;
  if (ESP.getMaxAllocHeap() < HEAP_MIN_BLOCK) {
    if (!lowSince) lowSince = millis();
    else if (millis() - lowSince > HEAP_LOW_MS) heapRestart(true, "playing");
  } else {
    lowSince = 0;
  }
}

// ---- 连接时按键不丢 ----
// connecttohost() 会阻塞(DNS/TCP/TLS 连不上时可长达数秒),这期间 loop() 轮询不到按键。
// 所以只在"连接中"这段时间用中断记下 PREV/NEXT 的按下,连接结束后马上处理。
volatile bool navArm = false;
volatile bool navPrevHit = false, navNextHit = false;
volatile uint32_t navPrevT = 0, navNextT = 0;
void IRAM_ATTR isrPrev() {
  if (!navArm) return;
  uint32_t n = millis();
  if (n - navPrevT > 150) { navPrevT = n; navPrevHit = true; }
}
void IRAM_ATTR isrNext() {
  if (!navArm) return;
  uint32_t n = millis();
  if (n - navNextT > 150) { navNextT = n; navNextHit = true; }
}

// 连接当前电台(按 altIdx 选主/备用网址)
void startStream() {
  if (ESP.getMaxAllocHeap() < HEAP_MIN_BLOCK) heapRestart(false, "before connect");  // 内存不够,连了也会卡
  String u = stationURL(currentSongIndex, altIdx);
  Serial.printf("Connect #%u: %s (free %u, max %u)\n", (unsigned)altIdx, u.c_str(), ESP.getFreeHeap(), ESP.getMaxAllocHeap());
  runSince = 0;
  navPrevHit = navNextHit = false;
  navArm = true;
  audio.connecttohost(u.c_str());
  navArm = false;
  lastStreamTry = millis();
}

// 重新连接当前电台(WiFi 已连上时才有意义)
void reconnectStream() {
  lastStreamTry = millis();
  if (songURLs.empty()) return;
  audio.stopSong();
  restoreFromAd();
  startStream();
  showCHVL();
  for (int i = 0; i < 50 && !navPrevHit && !navNextHit; i++) {  // 有按键等着处理就别再空等
    audio.loop();  // 让缓冲区先填一些
  }
  digitalWrite(LED_status, HIGH);
}

void stepStationNoSave(int dir) {
  int n = (int)songURLs.size();
  currentSongIndex = (currentSongIndex + dir + n) % n;
  currentSongTitle = songTitles[currentSongIndex];
  altIdx = 0;        // 换台: 从主网址开始
  songView = false;  // 换台: 取消歌名显示,旧歌名也作废
  lastArtist = "";
  lastSong = "";
  if (!adMuted) applyVolume(volume);  // 套用这台电台的增益
  showCHVL();
}

void stepStation(int dir) {
  stepStationNoSave(dir);
  savePreferences();
}

// 按键连按合并: 每按一下只换台号和显示,按键停下 NAV_IDLE_MS 之后才真正连接一次。
// 这样连按切台时,中间经过的电台不会真的去建立连接(省内存,也不会卡)。
// 按住不放: 每 NAV_REPEAT_MS 连续换一台。
const unsigned long NAV_IDLE_MS = 400;
const unsigned long NAV_REPEAT_MS = 500;

void stationButton(int pin, int dir, volatile bool& hit) {
  bool pressed = hit || digitalRead(pin) == LOW;  // 连接阻塞期间按下的(hit)也算
  hit = false;
  if (!pressed || songURLs.empty()) return;
  previousMillis = millis();
  audio.stopSong();
  Serial.println(dir > 0 ? F("Next button pressed") : F("Previous button pressed"));
  stepStationNoSave(dir);

  unsigned long lastAct = millis(), lastStep = lastAct, pUp = 0, nUp = 0;
  bool pDown = (digitalRead(PREV_BUTTON_PIN) == LOW);
  bool nDown = (digitalRead(NEXT_BUTTON_PIN) == LOW);
  while (true) {
    unsigned long now = millis();
    bool p = (digitalRead(PREV_BUTTON_PIN) == LOW);
    bool n = (digitalRead(NEXT_BUTTON_PIN) == LOW);
    if (p && !pDown && now - pUp > 40) { stepStationNoSave(-1); lastStep = lastAct = now; }  // 新的一按(去抖 40ms)
    if (n && !nDown && now - nUp > 40) { stepStationNoSave(+1); lastStep = lastAct = now; }
    if (!p && pDown) pUp = now;
    if (!n && nDown) nUp = now;
    pDown = p;
    nDown = n;
    if (p || n) {
      lastAct = now;
      if (now - lastStep >= NAV_REPEAT_MS) {  // 按住不放: 连续换台
        stepStationNoSave(p ? -1 : +1);
        lastStep = now;
      }
    }
    if (!p && !n && now - lastAct >= NAV_IDLE_MS) break;
    delay(5);
  }
  savePreferences();  // 只在最后写一次(减少 flash 写入)
  restoreFromAd();
  startStream();
  for (int i = 0; i < 3; i++) {
    audio.loop();
  }
}

void changeVolume(int amount) {
  if (millis() - lastVolumeChangeTime >= VOLUME_CHANGE_DELAY) {
    volume = constrain(volume + amount, 0, 21);
    adMuted = false;  // 用户手动调音量,取消广告静音状态
    applyVolume(volume);
    lastVolumeChangeTime = millis();
    savePreferences();
    Serial.print("currentVolume:");
    Serial.println(volume);
    showCHVL();
  }
}

bool anyButtonDown() {
  return digitalRead(VOLUME_UP_PIN) == LOW || digitalRead(VOLUME_DOWN_PIN) == LOW || digitalRead(PREV_BUTTON_PIN) == LOW || digitalRead(NEXT_BUTTON_PIN) == LOW;
}

// 自动音量: 音量跟随 WiFi 信号(信号越弱音量越大)。再按任意键退出,并恢复手动音量。
void autoVolumeMode() {
  show2("Auto Volume", "Follow RSSI");
  delay(500);
  while (digitalRead(VOLUME_UP_PIN) == LOW || digitalRead(VOLUME_DOWN_PIN) == LOW) {
    audio.loop();  // 等按键松开
  }

  // RSSI: -70(弱) .. -34(强)  ->  Volume: 21(最大) .. 10(最小)
  const int minRSSI = -65;
  const int maxRSSI = -45;
  const int minVol = 18;
  const int maxVol = 9;
  unsigned long last = 500;

  while (true) {
    audio.loop();
    heapGuard();

    if (WiFi.status() != WL_CONNECTED) {
      if (millis() - lastWifiTry > 5000) {
        connectSavedWiFi();
        lastWifiTry = millis();
      }
    } else if (!audio.isRunning() && millis() - lastStreamTry > 3000) {
      pickNextURL();
      reconnectStream();
    }

    if (millis() - last >= 3000) {
      last = millis();

      float t, h;
      bool ok = readAHT(t, h);

      int rssi = WiFi.RSSI();
      int rssiC = constrain(rssi, minRSSI, maxRSSI);
      int autoVol = map(rssiC, maxRSSI, minRSSI, maxVol, minVol);
      Serial.printf("SSID: %s, RSSI: %d, autoVol: %d\n", WiFi.SSID().c_str(), rssi, autoVol);

      u8g2.clearBuffer();
      if (ok) {
        drawHT(h, t);
      } else {
        u8g2.setCursor(0, 14);
        u8g2.print("Auto Volume ctrl");
      }
      u8g2.setCursor(0, 30);
      u8g2.print("RSSI:");
      u8g2.print(rssi);
      u8g2.setCursor(70, 30);
      u8g2.print("vol:");
      u8g2.print(autoVol);
      u8g2.sendBuffer();

      applyVolume(autoVol);
    }

    if (anyButtonDown()) {
      while (anyButtonDown()) {
        audio.loop();  // 吃掉这次按键,避免退出时顺便切台/调音量
      }
      applyVolume(volume);  // 恢复手动音量
      showCHVL();
      return;
    }
  }
}

void keyButton() {
  infoButton();
  stationButton(PREV_BUTTON_PIN, -1, navPrevHit);
  stationButton(NEXT_BUTTON_PIN, +1, navNextHit);

  if (digitalRead(VOLUME_UP_PIN) == LOW && digitalRead(VOLUME_DOWN_PIN) == LOW) {
    autoVolumeMode();
    return;
  }
  if (digitalRead(VOLUME_UP_PIN) == LOW) changeVolume(1);
  if (digitalRead(VOLUME_DOWN_PIN) == LOW) changeVolume(-1);
}

// 串口 "*" 命令: 显示温湿度和 IP,按 VOL 键或发串口数据退出
void showEnvMode() {
  unsigned long last = 0;
  while (true) {
    audio.loop();
    if (millis() - last >= 1000) {
      last = millis();
      float t, h;
      u8g2.clearBuffer();
      if (readAHT(t, h)) {
        Serial.printf("Temperature: %.1f C, Humidity: %.1f %%rH\n", t, h);
        drawHT(h, t);
      } else {
        u8g2.setCursor(0, 14);
        u8g2.print("AHT error");
      }
      u8g2.setCursor(0, 30);
      u8g2.print(WiFi.localIP().toString());
      u8g2.sendBuffer();
    }
    if (Serial.available() || digitalRead(VOLUME_UP_PIN) == LOW || digitalRead(VOLUME_DOWN_PIN) == LOW) {
      while (digitalRead(VOLUME_UP_PIN) == LOW || digitalRead(VOLUME_DOWN_PIN) == LOW) {
        audio.loop();
      }
      showCHVL();
      return;
    }
  }
}

void handleSerial() {
  String r = Serial.readString();
  r.trim();
  if (r.length() == 0) return;
  Serial.println(F("Receive Serial info"));

  if (r.startsWith("http")) {
    Serial.println(F("Change Radio"));
    Serial.println(r);
    audio.connecttohost(r.c_str());
  } else if (r.equalsIgnoreCase("mute")) {
    audio.setVolume(0);
    Serial.println(F("Muted"));
    show2("Audio Mute", "Press Vol +/- unmute");
  } else if (r.equalsIgnoreCase("update")) {
    Serial.println(F("update: rebooting into OTA mode"));
    preferences.begin("RadioSettings", false);
    preferences.putBool("ota", true);
    preferences.end();
    delay(200);
    ESP.restart();
  } else if (r == "--") {
    Serial.println(F("Channel Down"));
    if (!songURLs.empty()) {
      stepStation(-1);
      restoreFromAd();
      startStream();
    }
  } else if (r == "++") {
    Serial.println(F("Channel Up"));
    if (!songURLs.empty()) {
      stepStation(+1);
      restoreFromAd();
      startStream();
    }
  } else if (r == "-") {
    Serial.println(F("Volume Down"));
    changeVolume(-1);
  } else if (r == "+") {
    Serial.println(F("Volume Up"));
    changeVolume(1);
  } else if (r == "0") {
    Serial.println(F("Gain=0"));
    digitalWrite(OLED_RST, LOW);
  } else if (r == "1") {
    Serial.println(F("Gain=1"));
    digitalWrite(OLED_RST, HIGH);
  } else if (r == "*") {
    showEnvMode();
  }
}

//////////////////////////////////// Setup ////////////////////////////////////

void setup() {
  Serial.begin(115200);
  delay(200);

  Serial.println();
  Serial.println("========== ESP32 BOOT ==========");
  Serial.printf("Reset reason: %d\n", (int)esp_reset_reason());

  pinMode(NEXT_BUTTON_PIN, INPUT_PULLUP);
  pinMode(PREV_BUTTON_PIN, INPUT_PULLUP);
  pinMode(VOLUME_UP_PIN, INPUT_PULLUP);
  pinMode(VOLUME_DOWN_PIN, INPUT_PULLUP);
  pinMode(INFO_BUTTON_PIN, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(PREV_BUTTON_PIN), isrPrev, FALLING);  // 只在连接阻塞时记录按键
  attachInterrupt(digitalPinToInterrupt(NEXT_BUTTON_PIN), isrNext, FALLING);
  delay(20);
  // 开机一直按住 Vol+ 和 Vol-(且没按切台键)也算要 OTA
  bool bootOTA = (digitalRead(VOLUME_UP_PIN) == LOW && digitalRead(VOLUME_DOWN_PIN) == LOW && digitalRead(PREV_BUTTON_PIN) != LOW && digitalRead(NEXT_BUTTON_PIN) != LOW);

  pinMode(LED_status, OUTPUT);
  digitalWrite(LED_status, LOW);

  pinMode(OLED_RST, OUTPUT);
  digitalWrite(OLED_RST, LOW);
  delay(100);
  digitalWrite(OLED_RST, HIGH);
  delay(100);
  digitalWrite(OLED_RST, LOW);
  delay(100);

  pinMode(SD_MODE, OUTPUT);
  digitalWrite(SD_MODE, HIGH);  // SD_MODE = High(Left channel), LOW(Shutdown)

  u8g2.begin();  // 这一步会把 Wire 初始化到 SDA=11 / SCL=12
  u8g2.setBusClock(400000);  // I2C 提速到 400kHz,滚动刷新时才不会拖慢音频
  u8g2.enableUTF8Print();
  u8g2.setFont(u8g2_font_unifont);
  if (updateBootCount() >= LB_BOOT_LIMIT) lowBatteryMode();  // 连续掉电重启: 不进入正常流程
  u8g2.clearBuffer();
  u8g2.setCursor(23, 15);
  u8g2.print("My Name iS");
  u8g2.setCursor(28, 30);
  u8g2.print("Very Cube");
  u8g2.sendBuffer();

  ahtOK = aht.begin();  // 必须在 u8g2.begin() 之后,I2C 引脚才对
  Serial.println(ahtOK ? F("AHT OK") : F("AHT not found"));
  delay(2000);

  WiFi.persistent(false);  // 不要每次 begin 都写 flash
  WiFi.setHostname("VeryCube");

  // 清除全部 WiFi
  if (digitalRead(PREV_BUTTON_PIN) == LOW && digitalRead(NEXT_BUTTON_PIN) == LOW && digitalRead(VOLUME_UP_PIN) == LOW && digitalRead(VOLUME_DOWN_PIN) == LOW) {
    Serial.println("reset Wifi");
    resetWifi();
  }

  // PREV + NEXT 同时按住 = 强制配网
  bool forcePortal = (digitalRead(PREV_BUTTON_PIN) == LOW && digitalRead(NEXT_BUTTON_PIN) == LOW);
  if (forcePortal) Serial.println("强制进入配网");

  // 连不上就一直重试(先试已保存的,再开配网热点),不再卡死在播放列表
  bool wifiOK = false;
  while (!wifiOK) {
    wifiOK = wifiSetup(forcePortal);
    forcePortal = false;
  }

  Serial.print("Current WiFi SSID: ");
  Serial.println(WiFi.SSID());
  Serial.print("IP Address: ");
  Serial.println(WiFi.localIP());
  show2("WiFi Connected", WiFi.SSID());
  delay(1000);

  Serial.println("===== Memory Info =====");
  Serial.printf("PSRAM found: %s\n", psramFound() ? "YES" : "NO");
  Serial.printf("Free PSRAM: %u bytes\n", ESP.getFreePsram());
  Serial.printf("Free Heap: %u bytes\n", ESP.getFreeHeap());
  Serial.printf("Min Free Heap: %u bytes\n", ESP.getMinFreeHeap());

  sntp_set_time_sync_notification_cb(timeavailable);
  sntp_servermode_dhcp(1);
  configTime(gmtOffset_sec, daylightOffset_sec, ntpServer1, ntpServer2);

  show2("(Press and Hold)", "Vol + & - Update");
  delay(1000);

  // OTA: 开机一直按住,或在提示出现的这 1 秒内按住 Vol+ 和 Vol-,或串口发送 update
  bool wantOTA = bootOTA || (digitalRead(VOLUME_UP_PIN) == LOW && digitalRead(VOLUME_DOWN_PIN) == LOW);
  preferences.begin("RadioSettings", false);
  if (preferences.getBool("ota", false)) {
    wantOTA = true;
    preferences.putBool("ota", false);  // 先清掉标记,失败也不会反复重启进 OTA
  }
  preferences.end();

  // OTA 要在 Audio 创建之前执行,TLS 握手才有足够的内存
  if (wantOTA) {
    Serial.printf("OTA: free heap %u, max block %u\n", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
    performFirmwareUpdate();  // 成功会自动重启;失败则继续正常开机
  }

  // 在线字库: 同样要在 Audio 创建之前(TLS 需要较多内存)
  loadRemoteFont();
  Serial.printf("Free heap after font: %u, max block %u\n", ESP.getFreeHeap(), ESP.getMaxAllocHeap());

  // 先下载播放列表: 这时 Audio 还没创建,内存最充足
  Serial.printf("Free heap before load: %u, max block %u\n", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
  bool havePlaylist = loadPlaylist();
  Serial.printf("Free heap after load: %u, max block %u\n", ESP.getFreeHeap(), ESP.getMaxAllocHeap());

  if (!havePlaylist) {
    // 播放列表下载失败: 改用内置的备用列表,按键仍可换台
    Serial.println(F("Playlist download failed. Using built-in list."));
    parsePlaylist(String(FALLBACK_PLAYLIST));
    usingFallback = true;
  }

  // 然后才创建 Audio
  // 高码率(64k+)防卡顿:关闭 WiFi 省电、CPU 全速
  WiFi.setSleep(false);
  setCpuFrequencyMhz(CPU_ACTIVE_MHZ);

  pAudio = new Audio();
  audio.setPinout(I2S_BCLK, I2S_LRC, I2S_DOUT);
  audio.setVolume(volume);
  Serial.printf("Free heap after Audio: %u, max block %u\n", ESP.getFreeHeap(), ESP.getMaxAllocHeap());

  if (songURLs.empty()) {
    show2("Playlist Error", "Restarting...");
    delay(3000);
    ESP.restart();
  }

  show2(usingFallback ? "Playlist Failed" : "Playlist Loaded", usingFallback ? "Use built-in list" : "Done");

  loadLastStation();  // 读取上次的电台序号和音量
  {
    preferences.begin("RadioSettings", false);
    bool skip = preferences.getBool("heapSkip", false);
    if (skip) preferences.putBool("heapSkip", false);
    preferences.end();
    if (skip && songURLs.size() > 1) {  // 上次在这台电台上内存耗尽重启: 这次跳到下一台
      Serial.printf("Skip heavy station: %s\n", currentSongTitle.c_str());
      currentSongIndex = (currentSongIndex + 1) % (int)songURLs.size();
      currentSongTitle = songTitles[currentSongIndex];
    }
  }
  applyVolume(volume);
  savePreferences();  // 保存当前电台名/网址

  // 开机欢迎语(Google TTS)。加了 8 秒超时:内存紧张或网络卡住时不会一直卡在这里
  Serial.printf("Before welcome TTS: free %u, max block %u\n", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
  bool ttsOK = audio.connecttospeech("Welcome Using Very Cube Internet Radio", "en");
  Serial.printf("TTS connect: %s\n", ttsOK ? "OK" : "FAILED");
  unsigned long ttsStart = millis();
  while (ttsOK && audio.isRunning() && millis() - ttsStart < 8000) {
    audio.loop();
    if (anyButtonDown()) break;
  }
  if (audio.isRunning()) audio.stopSong();  // 超时或按键,放弃欢迎语
  Serial.printf("After welcome TTS: free %u, max block %u, took %lu ms\n", ESP.getFreeHeap(), ESP.getMaxAllocHeap(), millis() - ttsStart);

  firstRun = false;

  Serial.println(volume);
  Serial.println(currentSongTitle);
  Serial.println(songURLs[currentSongIndex]);
  showCHVL();

  Serial.printf("Start stream: free %u, max block %u\n", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
  restoreFromAd();
  altIdx = 0;
  startStream();
  previousMillis = millis();
  Serial.printf("Stream started: free %u, max block %u\n", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
}

//////////////////////////////////// Loop ////////////////////////////////////

void loop() {
  if (!bootCountCleared && millis() > LB_STABLE_MS) {  // 稳定运行够久了: 异常开机计数清零
    bootCountCleared = true;
    setBootCount(0);
  }
  keyButton();
  audio.loop();
  heapGuard();
  if (audio.isRunning()) {
    if (!runSince) runSince = millis();
    lastRunSeen = millis();
  }
  scrollTick();
  if (adMuted && millis() - adMuteStart > AD_MUTE_MAX_MS) restoreFromAd();  // 超时保护
  digitalWrite(LED_status, LOW);

  // 正在按切台键时不要自动重连
  bool navHeld = (digitalRead(NEXT_BUTTON_PIN) == LOW || digitalRead(PREV_BUTTON_PIN) == LOW);
  if (!navHeld) {
    if (WiFi.status() != WL_CONNECTED) {
      if (!offlineMode) {  // 刚断线: 停播,显示断线画面,后台自动重连(不阻塞,画面才能闪)
        offlineMode = true;
        offlineTries = 0;
        audio.stopSong();
        setCpuFrequencyMhz(CPU_SAVE_MHZ);  // 没在播放了,降频省电
        lastWifiTry = millis();
        WiFi.reconnect();
        Serial.println(F("WiFi lost, CPU 80MHz"));
      }
      drawOffline();
      if (millis() - lastWifiTry > 10000) {
        lastWifiTry = millis();
        offlineTries++;
        if (offlineTries % 3 == 0) {
          connectSavedWiFi();  // 每 30 秒左右做一次完整重连(扫描 + 连接,会短暂卡住画面)
        } else {
          WiFi.reconnect();
        }
      }
    } else if (offlineMode) {  // 连回来了
      offlineMode = false;
      setCpuFrequencyMhz(CPU_ACTIVE_MHZ);  // 先升回全速,再恢复播放
      Serial.println(F("WiFi back, CPU 240MHz"));
      reconnectStream();
    } else if (!audio.isRunning() && millis() - lastStreamTry > 3000) {
      Serial.println(F("Stream stopped, reconnecting..."));
      pickNextURL();
      reconnectStream();
    }
  }

  if (millis() - previousMillis >= (unsigned long)interval) {
    if (!offlineMode) {
      if (songView && lastSong.length() > 0) showSongView();  // 按过 INFO 键: 继续显示歌手 - 歌名
      else showCHVL();
    }
    Serial.print("Set Volume: ");
    Serial.println(volume);
    Serial.printf("Heap: free %u, max block %u, min ever %u\n", ESP.getFreeHeap(), ESP.getMaxAllocHeap(), ESP.getMinFreeHeap());
    previousMillis = millis();
  }

  if (Serial.available()) {
    handleSerial();
  }
}

//////////////////////////////////// 音频库信息回调 ////////////////////////////////////
// 只打印编码/码率/内存相关的行(例如 "AACDecoder has been initialized, free Heap: ..."),
// 用来判断哪种编码的电台吃内存。
void audio_info(const char* info) {
  if (!info) return;
  if (strstr(info, "Decoder") || strstr(info, "AudioObjectType") || strstr(info, "SampleRate") ||
      strstr(info, "BitRate") || strstr(info, "bitrate") || strstr(info, "codec") ||
      strstr(info, "channels") || strstr(info, "SBR") || strstr(info, "Content-Type") ||
      strstr(info, "content-type")) {
    Serial.printf("AUDIO: %s | free %u, max %u\n", info, ESP.getFreeHeap(), ESP.getMaxAllocHeap());
  }
}

//////////////////////////////////// 歌曲/节目标题回调 ////////////////////////////////////

void audio_showstreamtitle(const char* title) {
  if (firstRun) return;
  Serial.print("streamtitle ");
  Serial.println(title ? title : "(null)");

  String t = title ? String(title) : String();
  t.trim();

  // 空标题或只有短横线: 计数,连续太多次就把画面恢复成电台名
  if (t.length() == 0 || t == "-") {
    retryNullTitle++;
    if (retryNullTitle > 10) {
      retryNullTitle = 0;
      showCHVL();
    }
    return;
  }
  retryNullTitle = 0;

  // 广告结束的标志: 收到了一个不是广告的标题
  if (t.indexOf("adContext=") < 0) restoreFromAd();

  // 广告
  if (t.indexOf("adContext=") >= 0) {
    show2("Advertisement", "Iklan/有广告");
    if (AD_MUTE && !adMuted) {
      adMuted = true;
      adMuteStart = millis();
      audio.setVolume(0);
      Serial.println(F("Ad detected: muted"));
    }
    return;
  }

  // "歌手 - 歌名"
  // 分隔符必须是 " - "(前后有空格),这样 A-Lin、Jay-Z 这类歌手名里的短横线不会被误拆;
  // 同时兼容 " – "(en dash)和 " — "(em dash)
  int dash = -1, sepLen = 3;
  const char* seps[] = {" - ", " \xE2\x80\x93 ", " \xE2\x80\x94 "};
  for (int k = 0; k < 3; k++) {
    int p = t.indexOf(seps[k]);
    if (p >= 0 && (dash < 0 || p < dash)) {
      dash = p;
      sepLen = (int)strlen(seps[k]);
    }
  }
  if (dash < 0) {  // 没有标准分隔符:整条当作标题显示,电台名放第二行
    lastArtist = t;
    lastSong = currentSongTitle;
    showScrolling(t, currentSongTitle);
    return;
  }
  String artist = t.substring(0, dash);
  String song = t.substring(dash + sepLen);
  artist.trim();
  song.trim();
  if (artist.length() == 0 || song.length() == 0) return;

  lastArtist = artist;
  lastSong = song;
  showScrolling(artist, song);
}
