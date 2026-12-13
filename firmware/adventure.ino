#include <SPI.h>
#include <SD.h>
#include <TFT_eSPI.h>
#include <ArduinoJson.h>
#include <Preferences.h>

// --- CYD HARDWARE CONFIG ---
#define INVERT_DISPLAY true    // Flip to false if black becomes bright white
#define TFT_BL_PIN     21
#define SD_CS_PIN      5
#define AUDIO_PIN      26      // Built-in DAC/amp JST header

// XPT2046 Touch (bit-banged so it never conflicts with HSPI/VSPI)
#define XPT2046_IRQ    36
#define XPT2046_MOSI   32
#define XPT2046_MISO   39
#define XPT2046_CLK    25
#define XPT2046_CS     33

TFT_eSPI tft = TFT_eSPI();
Preferences prefs;

// --- BIT-BANGED XPT2046 TOUCH READER (ROTATION 3 / USB ON LEFT) ---
uint16_t readTouchChannel(uint8_t cmd) {
  uint16_t val = 0;
  digitalWrite(XPT2046_CS, LOW);
  for (int i = 7; i >= 0; i--) {
    digitalWrite(XPT2046_MOSI, (cmd >> i) & 1);
    digitalWrite(XPT2046_CLK, HIGH); delayMicroseconds(2);
    digitalWrite(XPT2046_CLK, LOW);  delayMicroseconds(2);
  }
  for (int i = 15; i >= 0; i--) {
    digitalWrite(XPT2046_CLK, HIGH); delayMicroseconds(2);
    if (digitalRead(XPT2046_MISO)) val |= (1 << i);
    digitalWrite(XPT2046_CLK, LOW);  delayMicroseconds(2);
  }
  digitalWrite(XPT2046_CS, HIGH);
  return (val >> 3) & 0x0FFF; // 12-bit result (0..4095)
}

bool getTouchPoint(int &tx, int &ty) {
  if (digitalRead(XPT2046_IRQ) == HIGH) return false;
  long rx = 0, ry = 0;
  for (int i = 0; i < 3; i++) {
    rx += readTouchChannel(0x90); // Swapped to X
    ry += readTouchChannel(0xD0); // Swapped to Y
  }
  rx /= 3; ry /= 3;
  if (rx < 100 || rx > 4000 || ry < 100 || ry > 4000) return false;

  // Calibrated for rotation(3) (USB port on the left)
  tx = constrain(map(rx, 3800, 200, 0, 320), 0, 319);
  ty = constrain(map(ry, 3800, 200, 0, 240), 0, 239);
  Serial.printf("Touch raw(%ld, %ld) -> screen(%d, %d)\n", rx, ry, tx, ty);
  return true;
}

// --- GAME STATE ---
struct GameState {
  char sceneId[24];
  int hp;
  int rations;
  int coin;
  int ward;
  int day;
  uint32_t flags;
  uint32_t runCount;
  bool activeRun;
} state;

struct Choice {
  char text[42];
  char next[24];
  int dHp, dRat, dCoin, dWard, dDay;
  uint8_t reqFlag;    // Must have this flag set (0 = none, 1..31 = bit index)
  uint8_t forbidFlag; // Must NOT have this flag set (0 = none, 1..31 = bit index)
  uint8_t setFlag;    // Sets this flag when chosen (0 = none, 1..31 = bit index)
  int reqCoin;
  int reqRat;
  bool valid;
};

// Active Scene Buffers
String sceneTitle, sceneArt, sceneBody;
String lastArtName = "";
Choice choices[4];
int choiceCount = 0;
bool isDeathScene = false;
bool isVictoryScene = false;
int textPage = 0;
int totalPages = 1;
String pages[6];

// --- AUDIO STINGERS ---
void playTone(int freq, int ms) {
  tone(AUDIO_PIN, freq, ms);
}
void playClick() { playTone(1200, 18); }
void playDeathDirge() {
  int notes[] = {330, 311, 293, 220};
  int durs[]  = {220, 220, 220, 550};
  for (int i = 0; i < 4; i++) { tone(AUDIO_PIN, notes[i], durs[i]); delay(durs[i] + 30); }
}

// --- SAVE / PERMADEATH SYSTEM ---
void saveState() {
  prefs.begin("sibylline", false);
  prefs.putString("scene", state.sceneId);
  prefs.putInt("hp", state.hp);
  prefs.putInt("rat", state.rations);
  prefs.putInt("coin", state.coin);
  prefs.putInt("ward", state.ward);
  prefs.putInt("day", state.day);
  prefs.putUInt("flags", state.flags);
  prefs.putUInt("runs", state.runCount);
  prefs.putBool("active", state.activeRun);
  prefs.end();
}

void wipeRunAndIncrement() {
  state.activeRun = false;
  state.runCount++;
  saveState();
}

void startNewRun() {
  strcpy(state.sceneId, "s001");
  state.hp = 10;
  state.rations = 4;
  state.coin = 5;
  state.ward = 10;
  state.day = 1;
  state.flags = 0;
  state.activeRun = true;
  lastArtName = "";
  saveState();
}

// --- STREAM 128x160 RGB565 ART IN 16-LINE STRIPS (CACHED TO STOP FLICKER) ---
void drawArt(const String& artName) {
  if (artName == lastArtName) return;

  String path = "/art/" + artName + ".bin";
  File f = SD.open(path);
  if (!f) {
    tft.fillRect(0, 24, 128, 160, TFT_DARKGREY);
    tft.setTextColor(TFT_LIGHTGREY, TFT_DARKGREY);
    tft.drawCentreString("NO ART", 64, 96, 2);
    lastArtName = "";
    return;
  }

  uint16_t stripBuf[128 * 16];
  tft.setSwapBytes(false);
  for (int y = 0; y < 160; y += 16) {
    size_t need = sizeof(stripBuf);
    uint8_t* dst = (uint8_t*)stripBuf;
    size_t got = 0;
    while (got < need && f.available()) {
      int n = f.read(dst + got, need - got);
      if (n <= 0) break;
      got += (size_t)n;
    }
    tft.pushImage(0, 24 + y, 128, 16, stripBuf);
  }
  tft.setSwapBytes(false);
  f.close();
  lastArtName = artName;
}

// --- WORD-WRAP & PAGINATE NARRATIVE (184px WIDE, 13 LINES PER PAGE) ---
void paginateText(const String& body) {
  totalPages = 0;
  textPage = 0;
  String curPage = "";
  String curLine = "";
  int lineCount = 0;
  const int maxChars = 28;
  const int maxLines = 13;

  int i = 0;
  while (i < (int)body.length()) {
    int sp = body.indexOf(' ', i);
    int nl = body.indexOf('\n', i);
    int end = body.length();
    bool forceBreak = false;

    if (nl != -1 && (sp == -1 || nl < sp)) { end = nl; forceBreak = true; }
    else if (sp != -1) { end = sp; }

    String word = body.substring(i, end);
    if ((int)(curLine.length() + word.length() + 1) > maxChars) {
      curPage += curLine + "\n";
      curLine = word;
      lineCount++;
      if (lineCount >= maxLines && totalPages < 5) {
        pages[totalPages++] = curPage;
        curPage = "";
        lineCount = 0;
      }
    } else {
      if (curLine.length() > 0) curLine += " ";
      curLine += word;
    }

    if (forceBreak) {
      curPage += curLine + "\n";
      curLine = "";
      lineCount++;
      if (lineCount >= maxLines && totalPages < 5) {
        pages[totalPages++] = curPage;
        curPage = "";
        lineCount = 0;
      }
    }
    i = end + 1;
  }
  if (curLine.length() > 0) curPage += curLine;
  if (curPage.length() > 0 && totalPages < 6) pages[totalPages++] = curPage;
  if (totalPages == 0) { pages[0] = ""; totalPages = 1; }
}

// --- RENDER UI ---
void drawHUD() {
  tft.fillRect(0, 0, 320, 23, 0x18E3); // Dark slate
  tft.drawFastHLine(0, 23, 320, 0x52AA);
  tft.setTextColor(TFT_GOLD, 0x18E3);
  tft.setTextSize(1);
  tft.setCursor(4, 7);
  tft.printf("D%d | %s", state.day, sceneTitle.substring(0, 14).c_str());

  tft.setCursor(150, 7);
  tft.setTextColor(state.hp <= 3 ? TFT_RED : TFT_WHITE, 0x18E3);
  tft.printf("HP:%d ", state.hp);
  tft.setTextColor(state.rations <= 1 ? TFT_ORANGE : TFT_WHITE, 0x18E3);
  tft.printf("FD:%d ", state.rations);
  tft.setTextColor(TFT_YELLOW, 0x18E3);
  tft.printf("CN:%d ", state.coin);
  tft.setTextColor(state.ward <= 3 ? TFT_MAGENTA : TFT_CYAN, 0x18E3);
  tft.printf("WD:%d", state.ward);
}

void drawTextPane() {
  tft.fillRect(129, 24, 191, 160, TFT_BLACK);
  tft.setTextColor(0xDEDB, TFT_BLACK); // Parchment white
  tft.setTextSize(1);
  int y = 28;
  String p = pages[textPage];
  int start = 0;
  while (start < (int)p.length()) {
    int nl = p.indexOf('\n', start);
    if (nl == -1) nl = p.length();
    tft.setCursor(133, y);
    tft.print(p.substring(start, nl));
    y += 11;
    start = nl + 1;
  }
  if (totalPages > 1) {
    tft.setTextColor(TFT_GOLD, TFT_BLACK);
    tft.setCursor(255, 173);
    tft.printf("[%d/%d TAP]", textPage + 1, totalPages);
  }
}

void drawChoices() {
  tft.fillRect(0, 185, 320, 55, 0x10A2);
  tft.drawFastHLine(0, 185, 320, 0x52AA);

  if (isDeathScene || isVictoryScene) {
    uint16_t col = isDeathScene ? 0x6000 : 0x0320;
    tft.fillRoundRect(40, 194, 240, 38, 4, col);
    tft.drawRoundRect(40, 194, 240, 38, 4, TFT_WHITE);
    tft.setTextColor(TFT_WHITE, col);
    tft.drawCentreString(isDeathScene ? "YOU DIED - TAP TO RESTART" : "CAMPAIGN COMPLETE - TAP", 160, 206, 2);
    return;
  }

  for (int i = 0; i < choiceCount && i < 4; i++) {
    int col = i % 2;
    int row = i / 2;
    int x = col * 160 + 2;
    int y = 188 + row * 26;
    uint16_t bg = choices[i].valid ? 0x2145 : 0x1082;
    uint16_t fg = choices[i].valid ? TFT_WHITE : TFT_DARKGREY;
    tft.fillRoundRect(x, y, 156, 23, 3, bg);
    tft.drawRoundRect(x, y, 156, 23, 3, choices[i].valid ? 0x6B4D : 0x3186);
    tft.setTextColor(fg, bg);
    tft.setTextSize(1);
    tft.setCursor(x + 5, y + 8);
    tft.print(String(choices[i].text).substring(0, 24));
  }
}

// --- LOAD SCENE FROM MICROSD ---
bool loadScene(const char* id) {
  String path = "/scenes/" + String(id) + ".json";
  File f = SD.open(path);
  if (!f) {
    tft.fillScreen(TFT_RED);
    tft.drawCentreString("MISSING: " + path, 160, 110, 2);
    return false;
  }

  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, f);
  f.close();
  if (err) return false;

  strcpy(state.sceneId, id);
  sceneTitle     = doc["title"] | "Unknown";
  sceneArt       = doc["art"]   | "ulswater";
  sceneBody      = doc["text"]  | "";
  isDeathScene   = doc["death"] | false;
  isVictoryScene = doc["victory"] | false;

  choiceCount = 0;
  JsonArray arr = doc["choices"].as<JsonArray>();
  for (JsonObject c : arr) {
    if (choiceCount >= 4) break;
    Choice& ch = choices[choiceCount];
    strlcpy(ch.text, c["text"] | "...", sizeof(ch.text));
    strlcpy(ch.next, c["next"] | "s001", sizeof(ch.next));
    ch.dHp        = c["hp"]          | 0;
    ch.dRat       = c["rat"]         | 0;
    ch.dCoin      = c["coin"]        | 0;
    ch.dWard      = c["ward"]        | 0;
    ch.dDay       = c["day"]         | 0;
    ch.reqFlag    = c["req_flag"]    | 0;
    ch.forbidFlag = c["forbid_flag"] | 0;
    ch.setFlag    = c["set_flag"]    | 0;
    ch.reqCoin    = c["req_coin"]    | 0;
    ch.reqRat     = c["req_rat"]     | 0;

    bool reqOk    = (ch.reqFlag == 0) || ((state.flags & (1UL << ch.reqFlag)) != 0);
    bool forbidOk = (ch.forbidFlag == 0) || ((state.flags & (1UL << ch.forbidFlag)) == 0);
    bool resOk    = (state.coin >= ch.reqCoin) && (state.rations >= ch.reqRat);
    ch.valid      = reqOk && forbidOk && resOk;
    choiceCount++;
  }

  if (isDeathScene) {
    wipeRunAndIncrement();
    playDeathDirge();
  } else {
    saveState();
  }

  paginateText(sceneBody);
  drawHUD();
  drawArt(sceneArt);
  drawTextPane();
  drawChoices();
  return true;
}

void applyChoice(int idx) {
  if (idx >= choiceCount || !choices[idx].valid) return;
  playClick();
  Choice& ch = choices[idx];
  state.hp      += ch.dHp;
  state.rations += ch.dRat;
  state.coin    += ch.dCoin;
  state.ward    += ch.dWard;
  state.day     += ch.dDay;
  if (ch.setFlag > 0) state.flags |= (1UL << ch.setFlag);

  if (state.hp <= 0) { loadScene("death_wounds"); return; }
  if (state.rations < 0) { loadScene("death_starve"); return; }
  if (state.ward <= 0) { loadScene("death_plague"); return; }

  loadScene(ch.next);
}

void setup() {
  Serial.begin(115200);
  pinMode(TFT_BL_PIN, OUTPUT);
  digitalWrite(TFT_BL_PIN, HIGH);

  tft.init();
  tft.setRotation(3); // Landscape, USB port on the left
  tft.invertDisplay(INVERT_DISPLAY);
  tft.fillScreen(TFT_BLACK);

  // Init bit-banged touch pins
  pinMode(XPT2046_CLK,  OUTPUT);
  pinMode(XPT2046_MOSI, OUTPUT);
  pinMode(XPT2046_CS,   OUTPUT);
  pinMode(XPT2046_MISO, INPUT);
  pinMode(XPT2046_IRQ,  INPUT);
  digitalWrite(XPT2046_CS, HIGH);
  digitalWrite(XPT2046_CLK, LOW);

  if (!SD.begin(SD_CS_PIN)) {
    tft.drawCentreString("INSERT MICROSD CARD", 160, 110, 2);
    while (1) delay(100);
  }

  prefs.begin("sibylline", true);
  state.activeRun = prefs.getBool("active", false);
  state.runCount  = prefs.getUInt("runs", 1);
  if (state.activeRun) {
    strlcpy(state.sceneId, prefs.getString("scene", "s001").c_str(), sizeof(state.sceneId));
    state.hp      = prefs.getInt("hp", 10);
    state.rations = prefs.getInt("rat", 4);
    state.coin    = prefs.getInt("coin", 5);
    state.ward    = prefs.getInt("ward", 10);
    state.day     = prefs.getInt("day", 1);
    state.flags   = prefs.getUInt("flags", 0);
    prefs.end();
  } else {
    prefs.end();
    startNewRun();
  }

  if (!loadScene(state.sceneId)) {
    startNewRun();
    loadScene("s001");
  }
}

void loop() {
  int tx, ty;
  if (getTouchPoint(tx, ty)) {
    if (ty < 24 && tx < 145) {
      playClick();
      startNewRun();
      loadScene("s001");
    } else if (ty >= 24 && ty < 185 && tx >= 128 && totalPages > 1) {
      playClick();
      textPage = (textPage + 1) % totalPages;
      drawTextPane();
    } else if (ty >= 186) {
      if (isDeathScene || isVictoryScene) {
        playClick();
        startNewRun();
        loadScene("s001");
      } else {
        int col = (tx < 160) ? 0 : 1;
        int row = (ty < 213) ? 0 : 1;
        applyChoice(row * 2 + col);
      }
    }
    delay(250);
  }
}
