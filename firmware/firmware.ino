#include <SPI.h>
#include <SD.h>
#include <TFT_eSPI.h>
#include <ArduinoJson.h>
#include <Preferences.h>

// --- CYD HARDWARE CONFIG ---
#define INVERT_DISPLAY true    // Flip to false if black becomes bright white
#define TFT_BL_PIN     21
#define SD_CS_PIN      5
#define AUDIO_PIN      22      // 22 = KY-006 Signal (S) on CN1/P3 | 26 = 2-pin speaker on SPEAK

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

// --- GAME STATE (64-BIT FLAGS + ONE-SHOT AUDIO TRACKING) ---
struct GameState {
  char sceneId[24];
  int hp;
  int rations;
  int coin;
  int ward;
  int day;
  uint64_t flags;       // Supports flags 1..63
  uint32_t heardCues;   // Tracks which 80's scene songs have played this run
  uint32_t runCount;
  bool activeRun;
} state;

struct Choice {
  char text[42];
  char next[24];
  char failNext[24];    // Optional branch if a hidden risk roll fails
  int dHp, dRat, dCoin, dWard, dDay;
  uint8_t reqFlag;      // Must have this flag set (0 = none, 1..63)
  uint8_t forbidFlag;   // Must NOT have this flag set (0 = none, 1..63)
  uint8_t setFlag;      // Sets this flag when chosen (0 = none, 1..63)
  uint8_t riskPct;      // 0..100 chance to branch to failNext
  uint8_t safeFlag;     // Optional gear/knowledge flag that negates riskPct to 0%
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

// --- 80'S RETRO ONE-SHOT SCENE CUES (3-4.5s, PLAY ONCE PER RUN) ---
struct Note {
  uint16_t freq;  // 0 = rest
  uint16_t ms;
};

// Cue 0: Ulswater Shore & Fells (~3.7s)
const Note CUE_FELLS[] = {
  {587,170}, {698,170}, {880,170}, {1175,340}, {1047,170}, {880,170}, {698,320}, {0,120},
  {523,170}, {659,170}, {784,170}, {1047,340}, {988,170},  {880,170}, {587,520}, {0,60}
};
// Cue 1: Sunken Boathouse & Jetty (~3.6s)
const Note CUE_BOATHOUSE[] = {
  {494,220}, {587,220}, {740,260}, {659,220}, {587,320}, {0,120},
  {440,220}, {523,220}, {659,260}, {587,220}, {494,540}, {0,60}
};
// Cue 2: Perdita's Cottage Hearth (~3.5s)
const Note CUE_COTTAGE[] = {
  {659,180}, {784,180}, {880,260}, {784,180}, {659,180}, {587,300}, {0,100},
  {659,180}, {784,180}, {1047,260},{988,180}, {880,180}, {784,480}, {0,60}
};
// Cue 3: Fellsman's Inn & Peddler's Cart (~3.4s)
const Note CUE_INN[] = {
  {784,150}, {988,150}, {1175,220}, {988,150}, {1319,220}, {1175,150}, {988,220}, {0,100},
  {880,150}, {1047,150},{1319,220}, {1175,150},{988,150},  {880,150},  {784,460}, {0,60}
};
// Cue 4: Royal Preserves & Poacher's Hollow (~3.5s)
const Note CUE_PRESERVES[] = {
  {523,190}, {0,60},  {622,190}, {0,60},  {784,250}, {740,190}, {622,250}, {0,130},
  {587,190}, {0,60},  {698,190}, {0,60},  {880,250}, {831,190}, {523,500}, {0,60}
};
// Cue 5: Marsh Causeway (~3.8s)
const Note CUE_MARSH[] = {
  {554,240}, {523,240}, {494,320}, {0,120}, {622,240}, {587,240}, {554,320}, {0,120},
  {494,220}, {523,220}, {554,260}, {466,620}, {0,60}
};
// Cue 6: Drowned Chapel & Abbey Crypts (~4.0s)
const Note CUE_CHAPEL[] = {
  {587,280}, {880,280}, {831,260}, {698,320}, {0,120},
  {659,280}, {988,280}, {932,260}, {880,300}, {587,640}, {0,60}
};
// Cue 7: Northern Crag & Ridge Ambush (~3.4s)
const Note CUE_AMBUSH[] = {
  {659,115}, {659,115}, {784,115}, {659,115}, {988,175}, {880,135}, {784,175}, {0,75},
  {587,115}, {587,115}, {698,115}, {587,115}, {880,175}, {784,135}, {698,175}, {0,75},
  {659,115}, {784,115}, {988,155}, {1319,420},{0,60}
};
// Cue 8: Earl Adrian's Sailing Balloon (~3.7s)
const Note CUE_BALLOON[] = {
  {659,140}, {784,140}, {988,140}, {1319,280}, {1175,140}, {1319,140}, {1568,360}, {0,120},
  {1319,140},{1175,140},{988,140}, {1175,260}, {1319,260}, {1568,540}, {0,60}
};
// Cue 9: Windsor Castle, Great Hall & Forge (~3.8s)
const Note CUE_WINDSOR[] = {
  {880,175}, {0,50},  {1047,175}, {1319,320}, {1175,175}, {1047,175}, {988,320}, {0,110},
  {784,175}, {988,175},{1175,300},{1047,175}, {988,175},  {1319,210}, {1175,460},{0,60}
};
// Cue 10: Westminster, Parliament & Dark Alley (~3.6s)
const Note CUE_LONDON[] = {
  {659,200}, {784,160}, {932,260}, {880,200}, {784,260}, {0,120},
  {622,200}, {740,160}, {880,260}, {784,200}, {659,540}, {0,60}
};
// Cue 11: Open Sea & Golden Horn Galley (~3.6s)
const Note CUE_SEA[] = {
  {587,160}, {784,160}, {988,240}, {880,160}, {784,160}, {659,240}, {0,100},
  {784,160}, {988,160}, {1175,240},{1047,160},{988,160}, {1175,200}, {1319,480}, {0,60}
};
// Cue 12: Siege of Constantinople, Trenches & Bazaar (~3.8s)
const Note CUE_SIEGE[] = {
  {659,160}, {698,160}, {831,240}, {698,160}, {659,160}, {587,240}, {0,100},
  {659,150}, {698,150}, {831,180}, {880,180}, {1047,260},{831,200}, {698,200}, {659,520}, {0,60}
};
// Cue 13: Field Lazaretto & Sunken Cistern (~3.9s)
const Note CUE_CISTERN[] = {
  {880,240}, {0,140}, {659,240}, {0,140}, {784,260}, {698,260}, {659,360}, {0,160},
  {587,240}, {0,120}, {523,260}, {440,620}, {0,60}
};
// Cue 14: Cumaean Cliffs, Sibyl's Cavern & Sanctum (~4.2s)
const Note CUE_ORACLE[] = {
  {659,210}, {988,210}, {1319,210}, {1568,400}, {1319,210}, {988,210},  {0,130},
  {587,210}, {880,210}, {1175,210}, {1480,400}, {1319,210}, {1175,210}, {1568,540}, {0,60}
};
// Cue 15: Campaign Victory Fanfare (~3.6s, always plays)
const Note CUE_VICTORY[] = {
  {784,140}, {988,140}, {1175,140}, {1568,300}, {1319,160}, {1568,300}, {0,100},
  {1175,140},{1319,140},{1568,140}, {1760,260}, {1568,180}, {1319,180}, {1568,620}, {0,60}
};
// Cue 16: Permadeath Dirge (~2.1s, always plays)
const Note CUE_DEATH[] = {
  {784,220}, {740,220}, {698,220}, {659,240}, {587,240}, {523,240}, {440,620}, {0,60}
};

const Note* curCue = nullptr;
int curCueLen = 0;
int curCueIdx = 0;
int activeCueId = -1;
unsigned long nextNoteTime = 0;

void stopCue() {
  curCue = nullptr;
  curCueLen = 0;
  curCueIdx = 0;
  activeCueId = -1;
  noTone(AUDIO_PIN);
}

void startCue(int cueId, const Note* notes, int len, bool forceReplay = false) {
  if (activeCueId != -1 && activeCueId != cueId) stopCue();
  if (!forceReplay && ((state.heardCues & (1UL << cueId)) != 0)) return;
  if (!forceReplay) state.heardCues |= (1UL << cueId);
  activeCueId = cueId;
  curCue = notes;
  curCueLen = len;
  curCueIdx = 0;
  nextNoteTime = millis() + 40;
}

void updateAudio() {
  if (!curCue || millis() < nextNoteTime) return;
  if (curCueIdx >= curCueLen) {
    stopCue();
    return;
  }
  Note n = curCue[curCueIdx++];
  if (n.freq > 0) {
    uint16_t dur = (n.ms > 20) ? (n.ms - 15) : n.ms;
    tone(AUDIO_PIN, n.freq, dur);
  } else {
    noTone(AUDIO_PIN);
  }
  nextNoteTime = millis() + n.ms;
}

void triggerSceneCue(const String& art, bool death, bool victory) {
  if (death)   { startCue(16, CUE_DEATH,   sizeof(CUE_DEATH)   / sizeof(Note), true); return; }
  if (victory) { startCue(15, CUE_VICTORY, sizeof(CUE_VICTORY) / sizeof(Note), true); return; }

  if      (art == "boathouse")                                                 startCue(1,  CUE_BOATHOUSE, sizeof(CUE_BOATHOUSE) / sizeof(Note));
  else if (art == "cottage")                                                   startCue(2,  CUE_COTTAGE,   sizeof(CUE_COTTAGE)   / sizeof(Note));
  else if (art == "inn" || art == "peddler")                                   startCue(3,  CUE_INN,       sizeof(CUE_INN)       / sizeof(Note));
  else if (art == "preserves" || art == "stag_hollow")                         startCue(4,  CUE_PRESERVES, sizeof(CUE_PRESERVES) / sizeof(Note));
  else if (art == "marsh")                                                     startCue(5,  CUE_MARSH,     sizeof(CUE_MARSH)     / sizeof(Note));
  else if (art == "chapel")                                                    startCue(6,  CUE_CHAPEL,    sizeof(CUE_CHAPEL)    / sizeof(Note));
  else if (art == "crag" || art == "ambush")                                   startCue(7,  CUE_AMBUSH,    sizeof(CUE_AMBUSH)    / sizeof(Note));
  else if (art == "balloon")                                                   startCue(8,  CUE_BALLOON,   sizeof(CUE_BALLOON)   / sizeof(Note));
  else if (art == "windsor" || art == "windsor_hall" || art == "forge")        startCue(9,  CUE_WINDSOR,   sizeof(CUE_WINDSOR)   / sizeof(Note));
  else if (art == "parliament" || art == "westminster" || art == "alley")      startCue(10, CUE_LONDON,    sizeof(CUE_LONDON)    / sizeof(Note));
  else if (art == "open_sea" || art == "galley")                               startCue(11, CUE_SEA,       sizeof(CUE_SEA)       / sizeof(Note));
  else if (art == "constantinople" || art == "trenches" || art == "bazaar")    startCue(12, CUE_SIEGE,     sizeof(CUE_SIEGE)     / sizeof(Note));
  else if (art == "lazaretto" || art == "cistern")                             startCue(13, CUE_CISTERN,   sizeof(CUE_CISTERN)   / sizeof(Note));
  else if (art == "bay_naples" || art == "sibyl_cave" || art == "sanctum" || art == "dawn_shore")
                                                                               startCue(14, CUE_ORACLE,    sizeof(CUE_ORACLE)    / sizeof(Note));
  else                                                                         startCue(0,  CUE_FELLS,     sizeof(CUE_FELLS)     / sizeof(Note));
}

void playBootTest() {
  int notes[] = {523, 659, 784, 1047, 1568};
  for (int i = 0; i < 5; i++) {
    tone(AUDIO_PIN, notes[i], 65);
    delay(80);
  }
  noTone(AUDIO_PIN);
}

void playClick() {
  tone(AUDIO_PIN, 1450, 18);
  if (curCue) nextNoteTime = millis() + 35;
}

void playHazardSting() {
  tone(AUDIO_PIN, 392, 90); delay(100);
  tone(AUDIO_PIN, 293, 160); delay(170);
  noTone(AUDIO_PIN);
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
  prefs.putULong64("flags64", state.flags);
  prefs.putUInt("cues", state.heardCues);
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
  // Tighter Hardcore Survival Economy
  state.hp = 8;
  state.rations = 3;
  state.coin = 4;
  state.ward = 8;
  state.day = 1;
  state.flags = 0;
  state.heardCues = 0;
  state.activeRun = true;
  lastArtName = "";
  stopCue();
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
    strlcpy(ch.text,     c["text"]      | "...",  sizeof(ch.text));
    strlcpy(ch.next,     c["next"]      | "s001", sizeof(ch.next));
    strlcpy(ch.failNext, c["fail_next"] | "",     sizeof(ch.failNext));
    ch.dHp        = c["hp"]          | 0;
    ch.dRat       = c["rat"]         | 0;
    ch.dCoin      = c["coin"]        | 0;
    ch.dWard      = c["ward"]        | 0;
    ch.dDay       = c["day"]         | 0;
    ch.reqFlag    = c["req_flag"]    | 0;
    ch.forbidFlag = c["forbid_flag"] | 0;
    ch.setFlag    = c["set_flag"]    | 0;
    ch.riskPct    = c["risk"]        | 0;
    ch.safeFlag   = c["safe_flag"]   | 0;
    ch.reqCoin    = c["req_coin"]    | 0;
    ch.reqRat     = c["req_rat"]     | 0;

    bool reqOk    = (ch.reqFlag == 0)    || ((state.flags & (1ULL << ch.reqFlag)) != 0);
    bool forbidOk = (ch.forbidFlag == 0) || ((state.flags & (1ULL << ch.forbidFlag)) == 0);
    bool resOk    = (state.coin >= ch.reqCoin) && (state.rations >= ch.reqRat);
    ch.valid      = reqOk && forbidOk && resOk;
    choiceCount++;
  }

  triggerSceneCue(sceneArt, isDeathScene, isVictoryScene);

  if (isDeathScene) {
    wipeRunAndIncrement();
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

  // Check hidden risk/reward gamble using ESP32 hardware TRNG
  if (ch.riskPct > 0 && ch.failNext[0] != '\0') {
    bool protectedByGear = (ch.safeFlag > 0) && ((state.flags & (1ULL << ch.safeFlag)) != 0);
    if (!protectedByGear) {
      uint32_t roll = esp_random() % 100;
      if (roll < ch.riskPct) {
        // Failed gamble: mark attempt flag if any, skip success rewards, play sting, jump to failNext
        if (ch.setFlag > 0) state.flags |= (1ULL << ch.setFlag);
        playHazardSting();
        loadScene(ch.failNext);
        return;
      }
    }
  }

  state.hp      += ch.dHp;
  state.rations += ch.dRat;
  state.coin    += ch.dCoin;
  state.ward    += ch.dWard;
  state.day     += ch.dDay;
  if (ch.setFlag > 0) state.flags |= (1ULL << ch.setFlag);

  if (state.hp <= 0)     { loadScene("death_wounds"); return; }
  if (state.rations < 0) { loadScene("death_starve"); return; }
  if (state.ward <= 0)   { loadScene("death_plague"); return; }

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

  playBootTest();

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
    state.hp        = prefs.getInt("hp", 8);
    state.rations   = prefs.getInt("rat", 3);
    state.coin      = prefs.getInt("coin", 4);
    state.ward      = prefs.getInt("ward", 8);
    state.day       = prefs.getInt("day", 1);
    state.flags     = prefs.getULong64("flags64", 0);
    state.heardCues = prefs.getUInt("cues", 0);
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
  updateAudio();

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
