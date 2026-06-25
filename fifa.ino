// ============================================================
//  FIFA World Cup 2026 Dashboard — ESP32 CYD Edition
//  Hardware : ESP32 CYD (Cheap Yellow Display)
//  Display  : TFT_eSPI (ILI9341, 320x240)
//  Touch    : XPT2046 (built-in on CYD)
//  Data     : football-data.org free API
//  Tap anywhere to advance pages manually.
//  Pages also auto-cycle every 10 seconds.
// ============================================================

#include <SPI.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <time.h>
#include <TFT_eSPI.h>
#include <XPT2046_Touchscreen.h>

// ============================================================
// WI-FI CREDENTIALS
// ============================================================
const char* ssid     = "edison science corner";
const char* password = "eeeeeeee";

// ============================================================
// FOOTBALL-DATA.ORG API KEY
// Free tier: https://www.football-data.org/client/register
// ============================================================
#define FD_API_KEY  "***********************"

// ============================================================
// CYD TOUCHSCREEN PINS
// ============================================================
#define XPT2046_IRQ  35   // T_IRQ
#define XPT2046_MOSI 32   // T_DIN
#define XPT2046_MISO 34   // T_OUT
#define XPT2046_CLK  25   // T_CLK
#define XPT2046_CS   33   // T_CS

#define SCREEN_WIDTH  320
#define SCREEN_HEIGHT 240

// ============================================================
// HARDWARE OBJECTS
// ============================================================
TFT_eSPI tft = TFT_eSPI();
SPIClass touchscreenSPI = SPIClass(VSPI);
XPT2046_Touchscreen touchscreen(XPT2046_CS, XPT2046_IRQ);

// ============================================================
// DATA STRUCTURES
// ============================================================
struct Match {
  char homeTeam[10];
  char awayTeam[10];
  char homeName[32];
  char awayName[32];
  char homeScore[6];
  char awayScore[6];
  char status[48];
  char state[12];   // "pre" | "in" | "post"
};

struct TeamEntry {
  char abbr[10];
  char displayName[24];
  int  gp, wins, draws, losses, gd, pts;
};

struct GroupStanding {
  char      groupName[24];
  TeamEntry teams[4];
};

#define MAX_MATCHES 20
Match matches[MAX_MATCHES];
int   matchCount        = 0;
int   currentMatchIndex = 0;

// Filtered indices
int liveMatchIndices[MAX_MATCHES];    int liveMatchCount     = 0; int currentLiveIndex     = 0;
int upcomingMatchIndices[MAX_MATCHES];int upcomingMatchCount = 0; int currentUpcomingIndex = 0;
int completedMatchIndices[MAX_MATCHES];int completedMatchCount= 0; int currentCompletedIndex= 0;

#define MAX_GROUPS 12
GroupStanding standings[MAX_GROUPS];
int groupCount        = 0;
int currentGroupIndex = 0;

// ============================================================
// PAGE SYSTEM
// ============================================================
enum Page { PAGE_LIVE, PAGE_UPCOMING, PAGE_RESULTS, PAGE_STANDINGS };
Page currentPage      = PAGE_LIVE;
int  currentPageIndex = 0;

// ============================================================
// TIMERS
// ============================================================
unsigned long lastFetchTime          = 0;
unsigned long lastStandingsFetchTime = 0;
unsigned long lastPageChangeTime     = 0;

const unsigned long fetchInterval          = 60000;   // 60 s (1 min)
const unsigned long standingsFetchInterval = 300000;  // 5 min
const unsigned long pageDuration           = 10000;   // 10 s auto-cycle

// ============================================================
// SWIPE DETECTION
// ============================================================
bool          wasTouched    = false;
int           touchStartX   = 0;   // calibrated pixel X at finger-down
int           touchStartY   = 0;   // calibrated pixel Y at finger-down
#define SWIPE_THRESHOLD   60   // pixels — movement > this = swipe, else = tap

// ============================================================
// COLOR THEMES (16-bit RGB565)
// ============================================================
struct Theme {
  uint16_t    bg, cardBg, border, textMain, textMuted;
  const char* name;
};

const Theme themes[] = {
  { 0x0842, 0x18C3, 0x07FF, 0xFFFF, 0x7BEF, "MIDNIGHT NEON"    },
  { 0x1805, 0x280B, 0xF81F, 0xFFFF, 0xBDF7, "CYBERPUNK PURPLE"  },
  { 0x000E, 0x00DF, 0x07E0, 0xEFFF, 0x867F, "OCEAN BREEZE"      },
  { 0x1000, 0x3080, 0xFD00, 0xFFFE, 0xD69A, "SUNSET GOLD"       },
  { 0x0100, 0x1224, 0xAFE0, 0xDFFF, 0x7BEF, "FOREST MOSS"       },
};
#define NUM_THEMES (sizeof(themes) / sizeof(Theme))
int currentThemeIndex = 0;

// ============================================================
// FUNCTION PROTOTYPES
// ============================================================
void connectWiFi();
void fetchWorldCupScores();
void fetchWorldCupStandings();
void drawUI();
void drawLivePage();
void drawUpcomingPage();
void drawResultsPage();
void drawStandingsPage();
void updateDynamicContent();
void drawFlag(const char* country, int x, int y, int w, int h);
void drawCenteredString(const char* buf, int y, int size, uint16_t color, uint16_t bg);
void advancePage();
void changeStandingsGroup(int direction);   // +1 = next group, -1 = previous group
void changeUpcomingMatch(int direction);    // +1 = next match, -1 = previous match
void changeResultMatch(int direction);      // +1 = next result,-1 = previous result
void drawSwipeArrows();                     // hint arrows shown on swipeable pages

// ============================================================
// SETUP
// ============================================================
void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("=== FIFA WC 2026 Dashboard — CYD Edition ===");

  // --- Touch init ---
  touchscreenSPI.begin(XPT2046_CLK, XPT2046_MISO, XPT2046_MOSI, XPT2046_CS);
  touchscreen.begin(touchscreenSPI);
  touchscreen.setRotation(1);

  // --- Display init ---
  tft.init();
  tft.setRotation(1);

  // --- WiFi + initial data fetch ---
  connectWiFi();
  fetchWorldCupScores();
  fetchWorldCupStandings();

  lastFetchTime          = millis();
  lastStandingsFetchTime = millis();
  lastPageChangeTime     = millis();

  drawUI();
}

// ============================================================
// MAIN LOOP
// ============================================================
void loop() {
  unsigned long now = millis();

  // ── Touch gesture detection (swipe vs tap) ────────────────
  bool isTouched = touchscreen.tirqTouched() && touchscreen.touched();

  if (isTouched && !wasTouched) {
    // Finger just landed — record start position
    TS_Point p  = touchscreen.getPoint();
    touchStartX = map(p.x, 200, 3700, 1, SCREEN_WIDTH);
    touchStartY = map(p.y, 240, 3800, 1, SCREEN_HEIGHT);
    wasTouched  = true;
  }

  if (!isTouched && wasTouched) {
    // Finger just lifted — evaluate gesture
    TS_Point p   = touchscreen.getPoint();
    int endX     = map(p.x, 200, 3700, 1, SCREEN_WIDTH);
    int deltaX   = endX - touchStartX;

    if (abs(deltaX) >= SWIPE_THRESHOLD) {
      // ── SWIPE detected → navigate within current page ──
      int dir = (deltaX < 0) ? +1 : -1;   // left = forward, right = back
      if      (currentPage == PAGE_STANDINGS) changeStandingsGroup(dir);
      else if (currentPage == PAGE_UPCOMING)  changeUpcomingMatch(dir);
      else if (currentPage == PAGE_RESULTS)   changeResultMatch(dir);
      else                                    advancePage();   // LIVE: tap-like
      lastPageChangeTime = now;
    } else {
      // ── TAP (no significant horizontal movement) → next page ──
      advancePage();
      lastPageChangeTime = now;
    }

    wasTouched = false;
    delay(250);   // debounce after any gesture
  }

  // 2. Auto-cycle pages every 10 s
  if (now - lastPageChangeTime >= pageDuration) {
    advancePage();
    lastPageChangeTime = now;
  }

  // 3. Fetch scores every 30 s
  if (now - lastFetchTime >= fetchInterval) {
    fetchWorldCupScores();
    lastFetchTime = now;
  }

  // 4. Fetch standings every 5 min
  if (now - lastStandingsFetchTime >= standingsFetchInterval) {
    fetchWorldCupStandings();
    lastStandingsFetchTime = now;
  }

  // 5. Update uptime / refresh counters each second
  updateDynamicContent();

  delay(20);
}

// ============================================================
// PAGE ADVANCE (manual tap OR auto-cycle)
// ============================================================
void advancePage() {
  currentPageIndex = (currentPageIndex + 1) % 4;

  if (currentPageIndex == 0) {
    currentPage = PAGE_LIVE;
    if (liveMatchCount > 0)
      currentLiveIndex = (currentLiveIndex + 1) % liveMatchCount;
  } else if (currentPageIndex == 1) {
    currentPage = PAGE_UPCOMING;
    if (upcomingMatchCount > 0)
      currentUpcomingIndex = (currentUpcomingIndex + 1) % upcomingMatchCount;
  } else if (currentPageIndex == 2) {
    currentPage = PAGE_RESULTS;
    if (completedMatchCount > 0)
      currentCompletedIndex = (currentCompletedIndex + 1) % completedMatchCount;
  } else {
    currentPage = PAGE_STANDINGS;
    if (groupCount > 0)
      currentGroupIndex = (currentGroupIndex + 1) % groupCount;
  }

  currentThemeIndex = (currentThemeIndex + 1) % NUM_THEMES;
  drawUI();
}

// ============================================================
// CHANGE STANDINGS GROUP  (direction: +1 = next, -1 = prev)
// ============================================================
void changeStandingsGroup(int direction) {
  if (groupCount == 0) return;
  currentGroupIndex = (currentGroupIndex + direction + groupCount) % groupCount;
  Serial.print("Standings group -> "); Serial.println(standings[currentGroupIndex].groupName);
  drawUI();
}

// ============================================================
// CHANGE UPCOMING MATCH  (direction: +1 = next, -1 = prev)
// ============================================================
void changeUpcomingMatch(int direction) {
  if (upcomingMatchCount == 0) return;
  currentUpcomingIndex = (currentUpcomingIndex + direction + upcomingMatchCount) % upcomingMatchCount;
  Serial.print("Upcoming match -> "); Serial.println(currentUpcomingIndex);
  drawUI();
}

// ============================================================
// CHANGE RESULT MATCH  (direction: +1 = next, -1 = prev)
// ============================================================
void changeResultMatch(int direction) {
  if (completedMatchCount == 0) return;
  currentCompletedIndex = (currentCompletedIndex + direction + completedMatchCount) % completedMatchCount;
  Serial.print("Result match -> "); Serial.println(currentCompletedIndex);
  drawUI();
}

// ============================================================
// SWIPE ARROWS  (drawn inside standings card as a UX hint)
// Drawn by drawStandingsPage() when groupCount > 1
// ============================================================
void drawSwipeArrows() {
  const Theme& t = themes[currentThemeIndex];
  // Left arrow  ◀  at x=22, centered vertically in card area
  tft.fillTriangle(22, 100,  32, 92,  32, 108, t.border);
  // Right arrow ▶  at x=298
  tft.fillTriangle(298, 100, 288, 92, 288, 108, t.border);
  // Small hint label
  tft.setTextSize(1);
  tft.setTextColor(t.textMuted, t.bg);
  tft.setCursor(90, 158);
  tft.print("< swipe to change group >");
}

// ============================================================
// WI-FI CONNECTION
// ============================================================
void connectWiFi() {
  tft.fillScreen(0x0842);
  tft.drawRoundRect(10, 10, 300, 220, 8, 0x07FF);

  tft.setTextSize(2);
  tft.setTextColor(0xFFFF, 0x0842);
  tft.setCursor(30, 60);
  tft.print("WiFi Connection");

  tft.setTextSize(1);
  tft.setTextColor(0x7BEF, 0x0842);
  tft.setCursor(30, 100);
  tft.print("SSID: ");
  tft.print(ssid);

  tft.setCursor(30, 130);
  tft.print("Connecting...");

  Serial.print("Connecting to WiFi: ");
  Serial.println(ssid);
  WiFi.begin(ssid, password);

  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 20) {
    delay(500);
    tft.print(".");
    Serial.print(".");
    attempts++;
  }

  tft.setCursor(30, 170);
  if (WiFi.status() == WL_CONNECTED) {
    tft.setTextColor(0x07E0, 0x0842);
    tft.print("Connected!");
    Serial.println("\nWiFi Connected!");
    // IST = UTC + 5 hours 30 minutes (offset: 19800 seconds)
    configTime(19800, 0, "pool.ntp.org", "time.nist.gov");
    delay(1500);
  } else {
    tft.setTextColor(0xFD00, 0x0842);
    tft.print("Failed — Demo Mode");
    Serial.println("\nWiFi Failed. Running offline demo.");
    delay(3000);
  }
}

// ============================================================
// TEAM LOOKUP TABLE  (team_id -> FIFA code & display name)
// ============================================================
struct TeamLookup { const char* id; const char* fifa_code; const char* name_en; };

const TeamLookup teamTable[] = {
  {"1","MEX","Mexico"},    {"2","RSA","S. Africa"},  {"3","KOR","S. Korea"},
  {"4","CZE","Czechia"},   {"5","CAN","Canada"},     {"6","BIH","Bosnia"},
  {"7","QAT","Qatar"},     {"8","SUI","Switzerland"},{"9","BRA","Brazil"},
  {"10","MAR","Morocco"},  {"11","HAI","Haiti"},     {"12","SCO","Scotland"},
  {"13","USA","USA"},      {"14","PAR","Paraguay"},  {"15","AUS","Australia"},
  {"16","TUR","Turkey"},   {"17","GER","Germany"},   {"18","CUW","Curacao"},
  {"19","CIV","Ivory Coast"},{"20","ECU","Ecuador"}, {"21","NED","Netherlands"},
  {"22","JPN","Japan"},    {"23","SWE","Sweden"},    {"24","TUN","Tunisia"},
  {"25","BEL","Belgium"},  {"26","EGY","Egypt"},     {"27","IRN","Iran"},
  {"28","NZL","New Zealand"},{"29","ESP","Spain"},   {"30","CPV","Cape Verde"},
  {"31","KSA","Saudi Arabia"},{"32","URU","Uruguay"},{"33","FRA","France"},
  {"34","SEN","Senegal"},  {"35","IRQ","Iraq"},      {"36","NOR","Norway"},
  {"37","ARG","Argentina"},{"38","ALG","Algeria"},   {"39","AUT","Austria"},
  {"40","JOR","Jordan"},   {"41","POR","Portugal"},  {"42","COD","DR Congo"},
  {"43","UZB","Uzbekistan"},{"44","COL","Colombia"}, {"45","ENG","England"},
  {"46","CRO","Croatia"},  {"47","GHA","Ghana"},     {"48","PAN","Panama"},
};
const int TEAM_TABLE_SIZE = sizeof(teamTable) / sizeof(TeamLookup);

// ============================================================
// FETCH MATCH SCORES
// ============================================================
void fetchWorldCupScores() {
  if (WiFi.status() != WL_CONNECTED) {
    // --- Offline demo fallback ---
    matchCount = 4;
    strncpy(matches[0].homeTeam,"ARG",9); strncpy(matches[0].awayTeam,"AUT",9);
    strncpy(matches[0].homeName,"Argentina",31); strncpy(matches[0].awayName,"Austria",31);
    strncpy(matches[0].homeScore,"2",5); strncpy(matches[0].awayScore,"1",5);
    strncpy(matches[0].status,"LIVE - 76'",47); strncpy(matches[0].state,"in",11);

    strncpy(matches[1].homeTeam,"USA",9); strncpy(matches[1].awayTeam,"MEX",9);
    strncpy(matches[1].homeName,"USA",31); strncpy(matches[1].awayName,"Mexico",31);
    strncpy(matches[1].homeScore,"0",5); strncpy(matches[1].awayScore,"0",5);
    strncpy(matches[1].status,"TODAY 20:00UTC",47); strncpy(matches[1].state,"pre",11);

    strncpy(matches[2].homeTeam,"ESP",9); strncpy(matches[2].awayTeam,"GER",9);
    strncpy(matches[2].homeName,"Spain",31); strncpy(matches[2].awayName,"Germany",31);
    strncpy(matches[2].homeScore,"2",5); strncpy(matches[2].awayScore,"0",5);
    strncpy(matches[2].status,"FULL TIME",47); strncpy(matches[2].state,"post",11);

    strncpy(matches[3].homeTeam,"BRA",9); strncpy(matches[3].awayTeam,"JPN",9);
    strncpy(matches[3].homeName,"Brazil",31); strncpy(matches[3].awayName,"Japan",31);
    strncpy(matches[3].homeScore,"3",5); strncpy(matches[3].awayScore,"1",5);
    strncpy(matches[3].status,"FULL TIME",47); strncpy(matches[3].state,"post",11);
  } else {
    Serial.println("Fetching WC scores...");

    time_t nowTime = time(nullptr);
    int waitCount = 0;
    while (nowTime < 10000000 && waitCount < 10) { delay(200); nowTime = time(nullptr); waitCount++; }

    char url[180];
    if (nowTime > 10000000) {
      time_t yesterday    = nowTime - 86400;
      time_t dayAfterTmrw = nowTime + 2 * 86400;
      struct tm* ti;
      char dateFrom[12], dateTo[12];
      ti = gmtime(&yesterday);    strftime(dateFrom, sizeof(dateFrom), "%Y-%m-%d", ti);
      ti = gmtime(&dayAfterTmrw); strftime(dateTo,   sizeof(dateTo),   "%Y-%m-%d", ti);
      snprintf(url, sizeof(url),
        "https://api.football-data.org/v4/competitions/WC/matches?dateFrom=%s&dateTo=%s",
        dateFrom, dateTo);
    } else {
      strcpy(url, "https://api.football-data.org/v4/competitions/WC/matches?status=LIVE,IN_PLAY,PAUSED,FINISHED,SCHEDULED,TIMED");
    }

    HTTPClient http;
    http.begin(url);
    http.addHeader("X-Auth-Token", FD_API_KEY);
    http.setTimeout(10000);
    int httpCode = http.GET();

    if (httpCode == HTTP_CODE_OK) {
      String payload = http.getString();

#if ARDUINOJSON_VERSION_MAJOR >= 7
      JsonDocument filter;
#else
      StaticJsonDocument<512> filter;
#endif
      filter["matches"][0]["homeTeam"]["tla"]      = true;
      filter["matches"][0]["homeTeam"]["shortName"] = true;
      filter["matches"][0]["awayTeam"]["tla"]      = true;
      filter["matches"][0]["awayTeam"]["shortName"] = true;
      filter["matches"][0]["score"]["fullTime"]["home"] = true;
      filter["matches"][0]["score"]["fullTime"]["away"] = true;
      filter["matches"][0]["status"]  = true;
      filter["matches"][0]["minute"]  = true;
      filter["matches"][0]["utcDate"] = true;

#if ARDUINOJSON_VERSION_MAJOR >= 7
      JsonDocument doc;
#else
      DynamicJsonDocument doc(16384);
#endif
      DeserializationError error = deserializeJson(doc, payload, DeserializationOption::Filter(filter));

      if (!error) {
        JsonArray mArr = doc["matches"].as<JsonArray>();
        int newCount = 0;
        Match newMatches[MAX_MATCHES];

        for (JsonVariant match : mArr) {
          if (newCount >= MAX_MATCHES) break;
          Match& m = newMatches[newCount];
          memset(&m, 0, sizeof(Match));

          const char* htla  = match["homeTeam"]["tla"].as<const char*>();
          const char* atla  = match["awayTeam"]["tla"].as<const char*>();
          const char* hname = match["homeTeam"]["shortName"].as<const char*>();
          const char* aname = match["awayTeam"]["shortName"].as<const char*>();

          strncpy(m.homeTeam, htla  ? htla  : "???", sizeof(m.homeTeam)-1);
          strncpy(m.awayTeam, atla  ? atla  : "???", sizeof(m.awayTeam)-1);
          strncpy(m.homeName, hname ? hname : "Home",sizeof(m.homeName)-1);
          strncpy(m.awayName, aname ? aname : "Away",sizeof(m.awayName)-1);

          int hs  = match["score"]["fullTime"]["home"] | 0;
          int as_ = match["score"]["fullTime"]["away"] | 0;
          snprintf(m.homeScore, sizeof(m.homeScore), "%d", hs);
          snprintf(m.awayScore, sizeof(m.awayScore), "%d", as_);

          const char* st = match["status"].as<const char*>();
          if (!st) st = "SCHEDULED";

          if (strcmp(st,"IN_PLAY")==0 || strcmp(st,"PAUSED")==0) {
            strncpy(m.state, "in", sizeof(m.state)-1);
            int minute = match["minute"] | 0;
            if (minute > 0) snprintf(m.status, sizeof(m.status), "LIVE - %d'", minute);
            else            strncpy(m.status, "LIVE", sizeof(m.status)-1);
          } else if (strcmp(st,"FINISHED")==0) {
            strncpy(m.state,  "post",      sizeof(m.state)-1);
            strncpy(m.status, "FULL TIME", sizeof(m.status)-1);
          } else {
            strncpy(m.state, "pre", sizeof(m.state)-1);
            const char* utcDate = match["utcDate"].as<const char*>();
            if (utcDate && strlen(utcDate) >= 16) {
              // Parse UTC time from API response
              int day=0, hour=0, min=0, month=0, year=0;
              sscanf(utcDate, "%d-%d-%dT%d:%d", &year, &month, &day, &hour, &min);
              // Convert UTC → IST (+5h 30min)
              min  += 30;
              hour += 5;
              if (min  >= 60) { min  -= 60; hour++; }
              if (hour >= 24) { hour -= 24; day++;  }
              snprintf(m.status, sizeof(m.status), "%02d/%02d %02d:%02d IST", day, month, hour, min);
            } else {
              strncpy(m.status, "UPCOMING", sizeof(m.status)-1);
            }
          }
          newCount++;
        }
        matchCount = newCount;
        memcpy(matches, newMatches, sizeof(Match) * matchCount);
        if (matchCount > 0) currentMatchIndex = currentMatchIndex % matchCount;
        else currentMatchIndex = 0;
        Serial.print("Synced matches: "); Serial.println(matchCount);
      } else {
        Serial.print("Parse error: "); Serial.println(error.c_str());
      }
    } else {
      Serial.print("HTTP error: "); Serial.println(httpCode);
    }
    http.end();
  }

  // Rebuild filtered index arrays
  liveMatchCount = upcomingMatchCount = completedMatchCount = 0;
  for (int i = 0; i < matchCount; i++) {
    if      (strcmp(matches[i].state,"in")   == 0 && liveMatchCount     < MAX_MATCHES) liveMatchIndices[liveMatchCount++]         = i;
    else if (strcmp(matches[i].state,"pre")  == 0 && upcomingMatchCount < MAX_MATCHES) upcomingMatchIndices[upcomingMatchCount++]  = i;
    else if (strcmp(matches[i].state,"post") == 0 && completedMatchCount< MAX_MATCHES) completedMatchIndices[completedMatchCount++]= i;
  }
  if (liveMatchCount      > 0) currentLiveIndex      = currentLiveIndex      % liveMatchCount;      else currentLiveIndex      = 0;
  if (upcomingMatchCount  > 0) currentUpcomingIndex  = currentUpcomingIndex  % upcomingMatchCount;  else currentUpcomingIndex  = 0;
  if (completedMatchCount > 0) currentCompletedIndex = currentCompletedIndex % completedMatchCount; else currentCompletedIndex = 0;
}

// ============================================================
// FETCH STANDINGS
// ============================================================
void fetchWorldCupStandings() {
  if (WiFi.status() != WL_CONNECTED) {
    groupCount = 3;
    strcpy(standings[0].groupName,"Group A");
    strcpy(standings[0].teams[0].abbr,"MEX"); strcpy(standings[0].teams[0].displayName,"Mexico");
    standings[0].teams[0].gp=2;standings[0].teams[0].wins=2;standings[0].teams[0].draws=0;standings[0].teams[0].losses=0;standings[0].teams[0].gd=3;standings[0].teams[0].pts=6;
    strcpy(standings[0].teams[1].abbr,"KOR"); strcpy(standings[0].teams[1].displayName,"S. Korea");
    standings[0].teams[1].gp=2;standings[0].teams[1].wins=1;standings[0].teams[1].draws=0;standings[0].teams[1].losses=1;standings[0].teams[1].gd=0;standings[0].teams[1].pts=3;
    strcpy(standings[0].teams[2].abbr,"CZE"); strcpy(standings[0].teams[2].displayName,"Czechia");
    standings[0].teams[2].gp=2;standings[0].teams[2].wins=0;standings[0].teams[2].draws=1;standings[0].teams[2].losses=1;standings[0].teams[2].gd=-1;standings[0].teams[2].pts=1;
    strcpy(standings[0].teams[3].abbr,"RSA"); strcpy(standings[0].teams[3].displayName,"S. Africa");
    standings[0].teams[3].gp=2;standings[0].teams[3].wins=0;standings[0].teams[3].draws=1;standings[0].teams[3].losses=1;standings[0].teams[3].gd=-2;standings[0].teams[3].pts=1;

    strcpy(standings[1].groupName,"Group B");
    strcpy(standings[1].teams[0].abbr,"CAN"); strcpy(standings[1].teams[0].displayName,"Canada");
    standings[1].teams[0].gp=2;standings[1].teams[0].wins=1;standings[1].teams[0].draws=1;standings[1].teams[0].losses=0;standings[1].teams[0].gd=6;standings[1].teams[0].pts=4;
    strcpy(standings[1].teams[1].abbr,"SUI"); strcpy(standings[1].teams[1].displayName,"Switzerland");
    standings[1].teams[1].gp=2;standings[1].teams[1].wins=1;standings[1].teams[1].draws=1;standings[1].teams[1].losses=0;standings[1].teams[1].gd=3;standings[1].teams[1].pts=4;
    strcpy(standings[1].teams[2].abbr,"BIH"); strcpy(standings[1].teams[2].displayName,"Bosnia");
    standings[1].teams[2].gp=2;standings[1].teams[2].wins=0;standings[1].teams[2].draws=1;standings[1].teams[2].losses=1;standings[1].teams[2].gd=-3;standings[1].teams[2].pts=1;
    strcpy(standings[1].teams[3].abbr,"QAT"); strcpy(standings[1].teams[3].displayName,"Qatar");
    standings[1].teams[3].gp=2;standings[1].teams[3].wins=0;standings[1].teams[3].draws=1;standings[1].teams[3].losses=1;standings[1].teams[3].gd=-6;standings[1].teams[3].pts=1;

    strcpy(standings[2].groupName,"Group C");
    strcpy(standings[2].teams[0].abbr,"BRA"); strcpy(standings[2].teams[0].displayName,"Brazil");
    standings[2].teams[0].gp=2;standings[2].teams[0].wins=1;standings[2].teams[0].draws=1;standings[2].teams[0].losses=0;standings[2].teams[0].gd=3;standings[2].teams[0].pts=4;
    strcpy(standings[2].teams[1].abbr,"MAR"); strcpy(standings[2].teams[1].displayName,"Morocco");
    standings[2].teams[1].gp=2;standings[2].teams[1].wins=1;standings[2].teams[1].draws=1;standings[2].teams[1].losses=0;standings[2].teams[1].gd=1;standings[2].teams[1].pts=4;
    strcpy(standings[2].teams[2].abbr,"SCO"); strcpy(standings[2].teams[2].displayName,"Scotland");
    standings[2].teams[2].gp=2;standings[2].teams[2].wins=1;standings[2].teams[2].draws=0;standings[2].teams[2].losses=1;standings[2].teams[2].gd=0;standings[2].teams[2].pts=3;
    strcpy(standings[2].teams[3].abbr,"HAI"); strcpy(standings[2].teams[3].displayName,"Haiti");
    standings[2].teams[3].gp=2;standings[2].teams[3].wins=0;standings[2].teams[3].draws=0;standings[2].teams[3].losses=2;standings[2].teams[3].gd=-4;standings[2].teams[3].pts=0;
    return;
  }

  Serial.println("Fetching WC standings...");
  HTTPClient http;
  http.begin("https://api.football-data.org/v4/competitions/WC/standings");
  http.addHeader("X-Auth-Token", FD_API_KEY);
  http.setTimeout(10000);
  int httpCode = http.GET();

  if (httpCode == HTTP_CODE_OK) {
    String payload = http.getString();

#if ARDUINOJSON_VERSION_MAJOR >= 7
    JsonDocument filter;
#else
    StaticJsonDocument<512> filter;
#endif
    filter["standings"][0]["group"]                       = true;
    filter["standings"][0]["table"][0]["team"]["tla"]     = true;
    filter["standings"][0]["table"][0]["team"]["shortName"]= true;
    filter["standings"][0]["table"][0]["playedGames"]     = true;
    filter["standings"][0]["table"][0]["won"]             = true;
    filter["standings"][0]["table"][0]["draw"]            = true;
    filter["standings"][0]["table"][0]["lost"]            = true;
    filter["standings"][0]["table"][0]["goalDifference"]  = true;
    filter["standings"][0]["table"][0]["points"]          = true;

#if ARDUINOJSON_VERSION_MAJOR >= 7
    JsonDocument doc;
#else
    DynamicJsonDocument doc(12288);
#endif
    DeserializationError error = deserializeJson(doc, payload, DeserializationOption::Filter(filter));

    if (!error) {
      JsonArray standArr = doc["standings"].as<JsonArray>();
      int newGroupCount = 0;
      GroupStanding newStandings[MAX_GROUPS];
      memset(newStandings, 0, sizeof(newStandings));

      for (JsonVariant standing : standArr) {
        if (newGroupCount >= MAX_GROUPS) break;
        const char* grp = standing["group"].as<const char*>();
        if (!grp) continue;

        GroupStanding& gs = newStandings[newGroupCount];
        char letter = grp[strlen(grp) - 1];
        snprintf(gs.groupName, sizeof(gs.groupName), "Group %c", letter);

        JsonArray table = standing["table"].as<JsonArray>();
        int teamIdx = 0;
        for (JsonVariant row : table) {
          if (teamIdx >= 4) break;
          TeamEntry& te = gs.teams[teamIdx];
          const char* tla   = row["team"]["tla"].as<const char*>();
          const char* sname = row["team"]["shortName"].as<const char*>();
          strncpy(te.abbr,        tla   ? tla   : "???", sizeof(te.abbr)-1);
          strncpy(te.displayName, sname ? sname : "???", sizeof(te.displayName)-1);
          te.gp     = row["playedGames"]    | 0;
          te.wins   = row["won"]            | 0;
          te.draws  = row["draw"]           | 0;
          te.losses = row["lost"]           | 0;
          te.gd     = row["goalDifference"] | 0;
          te.pts    = row["points"]         | 0;
          teamIdx++;
        }
        newGroupCount++;
      }
      groupCount = newGroupCount;
      memcpy(standings, newStandings, sizeof(GroupStanding) * groupCount);
      if (groupCount > 0) currentGroupIndex = currentGroupIndex % groupCount;
      else currentGroupIndex = 0;
      Serial.print("Synced groups: "); Serial.println(groupCount);
    } else {
      Serial.print("Standings parse error: "); Serial.println(error.c_str());
    }
  } else {
    Serial.print("Standings HTTP error: "); Serial.println(httpCode);
  }
  http.end();
}

// ============================================================
// MAIN UI DRAW ROUTER
// ============================================================
void drawUI() {
  const Theme& t = themes[currentThemeIndex];
  tft.fillScreen(t.bg);

  // Outer decorative bezel
  tft.drawRoundRect(4, 4, 312, 232, 8, t.border);
  tft.drawRoundRect(5, 5, 310, 230, 8, t.border);

  // Header title
  tft.setTextSize(1);
  tft.setTextColor(t.textMuted, t.bg);
  tft.setCursor(16, 16);
  if      (currentPage == PAGE_LIVE)     tft.print("WORLD CUP 2026 - LIVE SCORES");
  else if (currentPage == PAGE_UPCOMING) tft.print("WORLD CUP 2026 - UPCOMING FIXTURES");
  else if (currentPage == PAGE_RESULTS)  tft.print("WORLD CUP 2026 - RECENT RESULTS");
  else {
    char hdr[36];
    if (groupCount > 0) snprintf(hdr, sizeof(hdr), "WORLD CUP 2026 - %s STANDINGS", standings[currentGroupIndex].groupName);
    else strcpy(hdr, "WORLD CUP 2026 - GROUP STANDINGS");
    tft.print(hdr);
  }

  // Wi-Fi status dot
  if (WiFi.status() == WL_CONNECTED) tft.fillCircle(296, 19, 4, 0x07E0);
  else                                tft.fillCircle(296, 19, 4, 0xF800);

  // "TAP" hint icon (small touch hand indicator, top-right area)
  tft.setTextColor(t.textMuted, t.bg);
  tft.setCursor(272, 9);
  tft.print("TAP>");

  // Header divider
  tft.drawFastHLine(12, 28, 296, t.border);

  // Page content
  if      (currentPage == PAGE_LIVE)      drawLivePage();
  else if (currentPage == PAGE_UPCOMING)  drawUpcomingPage();
  else if (currentPage == PAGE_RESULTS)   drawResultsPage();
  else                                    drawStandingsPage();

  // Bottom status cards
  int statusY = 168;
  int statusH = 56;

  // Left card: match/group counter
  tft.fillRoundRect(16, statusY, 138, statusH, 6, t.cardBg);
  tft.drawRoundRect(16, statusY, 138, statusH, 6, t.border);
  tft.setTextSize(1);
  tft.setTextColor(t.textMuted, t.cardBg);
  tft.setCursor(24, statusY + 12);
  tft.print("VIEW STATE:");
  tft.setTextColor(t.textMain, t.cardBg);
  tft.setCursor(24, statusY + 30);
  if      (currentPage == PAGE_LIVE)     { char s[18]; snprintf(s,sizeof(s),"LIVE %d OF %d",currentLiveIndex+1,max(1,liveMatchCount)); tft.print(liveMatchCount>0 ? s : (char*)"NO LIVE GAMES"); }
  else if (currentPage == PAGE_UPCOMING) { char s[20]; snprintf(s,sizeof(s),"UPCOMING %d OF %d",currentUpcomingIndex+1,max(1,upcomingMatchCount)); tft.print(upcomingMatchCount>0 ? s : (char*)"NO UPCOMING"); }
  else if (currentPage == PAGE_RESULTS)  { char s[18]; snprintf(s,sizeof(s),"RESULT %d OF %d",currentCompletedIndex+1,max(1,completedMatchCount)); tft.print(completedMatchCount>0 ? s : (char*)"NO RESULTS"); }
  else                                   { char s[16]; snprintf(s,sizeof(s),"GROUP %d OF %d",currentGroupIndex+1,max(1,groupCount)); tft.print(groupCount>0 ? s : (char*)"0 GROUPS"); }

  // Right card: network info
  tft.fillRoundRect(166, statusY, 138, statusH, 6, t.cardBg);
  tft.drawRoundRect(166, statusY, 138, statusH, 6, t.border);
  tft.setTextSize(1);
  tft.setTextColor(t.textMuted, t.cardBg);
  tft.setCursor(174, statusY + 12);
  tft.print("NETWORK STATE:");
  tft.setTextColor(t.textMain, t.cardBg);
  tft.setCursor(174, statusY + 30);
  tft.print(WiFi.status() == WL_CONNECTED ? "ONLINE (WiFi)" : "DEMO MODE");
}

// ============================================================
// PAGE 1: LIVE MATCHES
// ============================================================
void drawLivePage() {
  const Theme& t = themes[currentThemeIndex];
  int cardY = 38;
  tft.fillRoundRect(16, cardY, 288, 120, 6, t.cardBg);
  tft.drawRoundRect(16, cardY, 288, 120, 6, t.border);

  if (liveMatchCount == 0) {
    drawCenteredString("NO ACTIVE GAMES",           cardY + 36, 2, t.textMain,  t.cardBg);
    drawCenteredString("Check upcoming or results", cardY + 70, 1, t.textMuted, t.cardBg);
  } else {
    const Match& m = matches[liveMatchIndices[currentLiveIndex]];
    drawFlag(m.homeTeam, 32, cardY + 22, 30, 20);
    tft.setTextSize(3); tft.setTextColor(t.textMain, t.cardBg);
    tft.setCursor(68, cardY + 22); tft.print(m.homeTeam);
    int homeNameX = max(20, (int)(64 - strlen(m.homeName)*6/2));
    tft.setTextSize(1); tft.setTextColor(t.textMuted, t.cardBg);
    tft.setCursor(homeNameX, cardY + 62); tft.print(m.homeName);

    drawFlag(m.awayTeam, 258, cardY + 22, 30, 20);
    tft.setTextSize(3); tft.setTextColor(t.textMain, t.cardBg);
    tft.setCursor(202, cardY + 22); tft.print(m.awayTeam);
    int awayNameX = max(166, (int)(256 - strlen(m.awayName)*6/2));
    tft.setTextSize(1); tft.setTextColor(t.textMuted, t.cardBg);
    tft.setCursor(awayNameX, cardY + 62); tft.print(m.awayName);

    char scoreStr[16];
    snprintf(scoreStr, sizeof(scoreStr), "%s-%s", m.homeScore, m.awayScore);
    drawCenteredString(scoreStr, cardY + 22, 3, t.textMain, t.cardBg);
    drawCenteredString(m.status, cardY + 86, 1, t.border,   t.cardBg);
  }
}

// ============================================================
// PAGE 2: UPCOMING FIXTURES
// ============================================================
void drawUpcomingPage() {
  const Theme& t = themes[currentThemeIndex];
  int cardY = 38;
  tft.fillRoundRect(16, cardY, 288, 120, 6, t.cardBg);
  tft.drawRoundRect(16, cardY, 288, 120, 6, t.border);

  if (upcomingMatchCount == 0) {
    drawCenteredString("NO UPCOMING GAMES",         cardY + 36, 2, t.textMain,  t.cardBg);
    drawCenteredString("Check standings or results",cardY + 70, 1, t.textMuted, t.cardBg);
  } else {
    const Match& m = matches[upcomingMatchIndices[currentUpcomingIndex]];
    drawFlag(m.homeTeam, 32, cardY + 22, 30, 20);
    tft.setTextSize(3); tft.setTextColor(t.textMain, t.cardBg);
    tft.setCursor(68, cardY + 22); tft.print(m.homeTeam);
    int homeNameX = max(20, (int)(64 - strlen(m.homeName)*6/2));
    tft.setTextSize(1); tft.setTextColor(t.textMuted, t.cardBg);
    tft.setCursor(homeNameX, cardY + 62); tft.print(m.homeName);

    drawFlag(m.awayTeam, 258, cardY + 22, 30, 20);
    tft.setTextSize(3); tft.setTextColor(t.textMain, t.cardBg);
    tft.setCursor(202, cardY + 22); tft.print(m.awayTeam);
    int awayNameX = max(166, (int)(256 - strlen(m.awayName)*6/2));
    tft.setTextSize(1); tft.setTextColor(t.textMuted, t.cardBg);
    tft.setCursor(awayNameX, cardY + 62); tft.print(m.awayName);

    drawCenteredString("VS",     cardY + 24, 3, t.border,   t.cardBg);
    drawCenteredString(m.status, cardY + 86, 1, t.border,   t.cardBg);

    if (upcomingMatchCount > 1) drawSwipeArrows();
  }
}

// ============================================================
// PAGE 3: RECENT RESULTS
// ============================================================
void drawResultsPage() {
  const Theme& t = themes[currentThemeIndex];
  int cardY = 38;
  tft.fillRoundRect(16, cardY, 288, 120, 6, t.cardBg);
  tft.drawRoundRect(16, cardY, 288, 120, 6, t.border);

  if (completedMatchCount == 0) {
    drawCenteredString("NO RECENT RESULTS",      cardY + 36, 2, t.textMain,  t.cardBg);
    drawCenteredString("Games not finished yet", cardY + 70, 1, t.textMuted, t.cardBg);
  } else {
    const Match& m = matches[completedMatchIndices[currentCompletedIndex]];
    drawFlag(m.homeTeam, 32, cardY + 22, 30, 20);
    tft.setTextSize(3); tft.setTextColor(t.textMain, t.cardBg);
    tft.setCursor(68, cardY + 22); tft.print(m.homeTeam);
    int homeNameX = max(20, (int)(64 - strlen(m.homeName)*6/2));
    tft.setTextSize(1); tft.setTextColor(t.textMuted, t.cardBg);
    tft.setCursor(homeNameX, cardY + 62); tft.print(m.homeName);

    drawFlag(m.awayTeam, 258, cardY + 22, 30, 20);
    tft.setTextSize(3); tft.setTextColor(t.textMain, t.cardBg);
    tft.setCursor(202, cardY + 22); tft.print(m.awayTeam);
    int awayNameX = max(166, (int)(256 - strlen(m.awayName)*6/2));
    tft.setTextSize(1); tft.setTextColor(t.textMuted, t.cardBg);
    tft.setCursor(awayNameX, cardY + 62); tft.print(m.awayName);

    char scoreStr[16];
    snprintf(scoreStr, sizeof(scoreStr), "%s-%s", m.homeScore, m.awayScore);
    drawCenteredString(scoreStr, cardY + 22, 3, t.textMain, t.cardBg);
    drawCenteredString(m.status, cardY + 86, 1, t.border,   t.cardBg);

    if (completedMatchCount > 1) drawSwipeArrows();
  }
}

// ============================================================
// PAGE 4: GROUP STANDINGS
// ============================================================
void drawStandingsPage() {
  const Theme& t = themes[currentThemeIndex];
  int cardY = 38;
  tft.fillRoundRect(16, cardY, 288, 120, 6, t.cardBg);
  tft.drawRoundRect(16, cardY, 288, 120, 6, t.border);

  if (groupCount == 0) {
    drawCenteredString("NO STANDINGS DATA",    cardY + 36, 2, t.textMain,  t.cardBg);
    drawCenteredString("Standings loading...", cardY + 70, 1, t.textMuted, t.cardBg);
  } else {
    const GroupStanding& gs = standings[currentGroupIndex];
    tft.setTextSize(1); tft.setTextColor(t.textMuted, t.cardBg);
    tft.setCursor(22, cardY+10); tft.print("P");
    tft.setCursor(64, cardY+10); tft.print("TEAM");
    tft.setCursor(130,cardY+10); tft.print("GP");
    tft.setCursor(154,cardY+10); tft.print("W");
    tft.setCursor(178,cardY+10); tft.print("D");
    tft.setCursor(202,cardY+10); tft.print("L");
    tft.setCursor(230,cardY+10); tft.print("GD");
    tft.setCursor(266,cardY+10); tft.print("PTS");
    tft.drawFastHLine(20, cardY+22, 280, t.border);

    int rowY = cardY + 28;
    for (int i = 0; i < 4; i++) {
      const TeamEntry& te = gs.teams[i];
      tft.setTextColor(t.textMuted, t.cardBg); tft.setCursor(22, rowY+2); tft.print(i+1);
      drawFlag(te.abbr, 40, rowY+1, 16, 11);
      tft.setTextColor(t.textMain, t.cardBg);
      tft.setCursor(64,  rowY+2); tft.print(te.abbr);
      tft.setCursor(130, rowY+2); tft.print(te.gp);
      tft.setCursor(154, rowY+2); tft.print(te.wins);
      tft.setCursor(178, rowY+2); tft.print(te.draws);
      tft.setCursor(202, rowY+2); tft.print(te.losses);
      tft.setCursor(230, rowY+2); if(te.gd>0) tft.print("+"); tft.print(te.gd);
      tft.setTextColor(t.border, t.cardBg);
      tft.setCursor(266, rowY+2); tft.print(te.pts);
      rowY += 22;
    }

    // Draw swipe arrows when multiple groups exist
    if (groupCount > 1) drawSwipeArrows();
  }
}

// ============================================================
// DYNAMIC CONTENT (uptime + refresh counters)
// ============================================================
void updateDynamicContent() {
  const Theme& t = themes[currentThemeIndex];
  static unsigned long lastUptimeDraw = 0;
  unsigned long now = millis();
  if (now - lastUptimeDraw < 1000) return;
  lastUptimeDraw = now;

  int statusY = 168;
  tft.setTextSize(1);
  tft.setTextColor(t.textMuted, t.cardBg); tft.setCursor(24,  statusY+44); tft.print("UP: ");
  tft.setTextColor(t.textMain,  t.cardBg);
  char upStr[16]; snprintf(upStr, sizeof(upStr), "%lus  ", now/1000); tft.print(upStr);

  tft.setTextColor(t.textMuted, t.cardBg); tft.setCursor(174, statusY+44); tft.print("REFRESH: ");
  tft.setTextColor(t.textMain,  t.cardBg);
  if (WiFi.status() == WL_CONNECTED) {
    char rStr[16]; snprintf(rStr, sizeof(rStr), "%lus ago  ", (now-lastFetchTime)/1000); tft.print(rStr);
  } else {
    tft.print("OFFLINE  ");
  }
}

// ============================================================
// VECTOR FLAG RENDERER
// ============================================================
void drawFlag(const char* country, int x, int y, int w, int h) {
  tft.drawRect(x, y, w, h, 0x5AEB);
  tft.fillRect(x+1, y+1, w-2, h-2, 0xFFFF);

  if (strcmp(country,"ARG")==0) {
    int b=h/3; tft.fillRect(x+1,y+1,w-2,b-1,0x7DDF); tft.fillRect(x+1,y+b,w-2,b,0xFFFF); tft.fillRect(x+1,y+b*2,w-2,h-b*2-1,0x7DDF); tft.fillCircle(x+w/2,y+h/2,b/4,0xFEE0);
  } else if (strcmp(country,"AUT")==0) {
    int b=h/3; tft.fillRect(x+1,y+1,w-2,b-1,0xF800); tft.fillRect(x+1,y+b,w-2,b,0xFFFF); tft.fillRect(x+1,y+b*2,w-2,h-b*2-1,0xF800);
  } else if (strcmp(country,"FRA")==0) {
    int b=w/3; tft.fillRect(x+1,y+1,b-1,h-2,0x001F); tft.fillRect(x+b,y+1,b,h-2,0xFFFF); tft.fillRect(x+b*2,y+1,w-b*2-1,h-2,0xF800);
  } else if (strcmp(country,"GER")==0) {
    int b=h/3; tft.fillRect(x+1,y+1,w-2,b-1,0x0000); tft.fillRect(x+1,y+b,w-2,b,0xF800); tft.fillRect(x+1,y+b*2,w-2,h-b*2-1,0xFD00);
  } else if (strcmp(country,"ESP")==0) {
    int b=h/4; tft.fillRect(x+1,y+1,w-2,b-1,0xF800); tft.fillRect(x+1,y+b,w-2,b*2,0xFD00); tft.fillRect(x+1,y+b*3,w-2,h-b*3-1,0xF800);
  } else if (strcmp(country,"ITA")==0) {
    int b=w/3; tft.fillRect(x+1,y+1,b-1,h-2,0x03E0); tft.fillRect(x+b,y+1,b,h-2,0xFFFF); tft.fillRect(x+b*2,y+1,w-b*2-1,h-2,0xF800);
  } else if (strcmp(country,"MEX")==0) {
    int b=w/3; tft.fillRect(x+1,y+1,b-1,h-2,0x03E0); tft.fillRect(x+b,y+1,b,h-2,0xFFFF); tft.fillRect(x+b*2,y+1,w-b*2-1,h-2,0xF800); tft.fillRect(x+b+b/2-1,y+h/2-1,3,3,0x7BEF);
  } else if (strcmp(country,"POL")==0) {
    tft.fillRect(x+1,y+1,w-2,h/2-1,0xFFFF); tft.fillRect(x+1,y+h/2,w-2,h-h/2-1,0xF800);
  } else if (strcmp(country,"BRA")==0) {
    tft.fillRect(x+1,y+1,w-2,h-2,0x03E0); tft.fillTriangle(x+w/2,y+2,x+2,y+h/2,x+w-2,y+h/2,0xFD00); tft.fillTriangle(x+w/2,y+h-2,x+2,y+h/2,x+w-2,y+h/2,0xFD00); tft.fillCircle(x+w/2,y+h/2,h/5,0x001F);
  } else if (strcmp(country,"NOR")==0) {
    tft.fillRect(x+1,y+1,w-2,h-2,0xF800); tft.fillRect(x+w/3-1,y+1,3,h-2,0xFFFF); tft.fillRect(x+1,y+h/2-1,w-2,3,0xFFFF); tft.fillRect(x+w/3,y+1,1,h-2,0x001F); tft.fillRect(x+1,y+h/2,w-2,1,0x001F);
  } else if (strcmp(country,"SEN")==0) {
    int b=w/3; tft.fillRect(x+1,y+1,b-1,h-2,0x03E0); tft.fillRect(x+b,y+1,b,h-2,0xFD00); tft.fillRect(x+b*2,y+1,w-b*2-1,h-2,0xF800); tft.fillCircle(x+b+b/2,y+h/2,2,0x03E0);
  } else if (strcmp(country,"ALG")==0) {
    tft.fillRect(x+1,y+1,w/2-1,h-2,0x03E0); tft.fillRect(x+w/2,y+1,w-w/2-1,h-2,0xFFFF); tft.fillCircle(x+w/2,y+h/2,h/4,0xF800); tft.fillCircle(x+w/2+2,y+h/2,h/4-1,0xFFFF); tft.fillCircle(x+w/2+1,y+h/2,2,0xF800);
  } else if (strcmp(country,"JOR")==0) {
    int b=h/3; tft.fillRect(x+1,y+1,w-2,b-1,0x0000); tft.fillRect(x+1,y+b,w-2,b,0xFFFF); tft.fillRect(x+1,y+b*2,w-2,h-b*2-1,0x03E0); tft.fillTriangle(x+1,y+1,x+w/3,y+h/2,x+1,y+h-2,0xF800); tft.fillCircle(x+w/10,y+h/2,1,0xFFFF);
  } else if (strcmp(country,"IRQ")==0) {
    int b=h/3; tft.fillRect(x+1,y+1,w-2,b-1,0xF800); tft.fillRect(x+1,y+b,w-2,b,0xFFFF); tft.fillRect(x+1,y+b*2,w-2,h-b*2-1,0x0000); tft.fillRect(x+w/2-2,y+b+2,4,h/3-4,0x03E0);
  } else if (strcmp(country,"CZE")==0) {
    tft.fillRect(x+1,y+1,w-2,h/2-1,0xFFFF); tft.fillRect(x+1,y+h/2,w-2,h-h/2-1,0xF800); tft.fillTriangle(x+1,y+1,x+w/2,y+h/2,x+1,y+h-2,0x001F);
  } else if (strcmp(country,"KOR")==0) {
    tft.fillRect(x+1,y+1,w-2,h-2,0xFFFF); tft.fillCircle(x+w/2,y+h/2,h/4,0xF800); tft.fillRect(x+w/2-h/4,y+h/2,h/2,2,0x001F); tft.fillCircle(x+w/2,y+h/2+2,2,0x001F);
  } else if (strcmp(country,"RSA")==0) {
    tft.fillRect(x+1,y+1,w-2,h/2-1,0xF800); tft.fillRect(x+1,y+h/2,w-2,h-h/2-1,0x001F); tft.fillRect(x+1,y+h/2-1,w-2,2,0xFFFF); tft.fillTriangle(x+1,y+1,x+w/2,y+h/2,x+1,y+h-2,0x03E0); tft.drawTriangle(x+1,y+1,x+w/2+1,y+h/2,x+1,y+h-2,0xFD00);
  } else if (strcmp(country,"USA")==0) {
    tft.fillRect(x+1,y+1,w-2,h-2,0xF800);
    for (int s=0;s<h-2;s+=4) tft.drawFastHLine(x+1,y+1+s,w-2,0xFFFF);
    tft.fillRect(x+1,y+1,w/3,h/2,0x001F);
  } else if (strcmp(country,"ENG")==0) {
    tft.fillRect(x+1,y+1,w-2,h-2,0xFFFF); tft.fillRect(x+w/2-1,y+1,3,h-2,0xF800); tft.fillRect(x+1,y+h/2-1,w-2,3,0xF800);
  } else if (strcmp(country,"POR")==0) {
    int b=w/3; tft.fillRect(x+1,y+1,b-1,h-2,0x03E0); tft.fillRect(x+b,y+1,w-b-1,h-2,0xF800); tft.fillCircle(x+b,y+h/2,h/5,0xFD00);
  } else if (strcmp(country,"NED")==0) {
    int b=h/3; tft.fillRect(x+1,y+1,w-2,b-1,0xF800); tft.fillRect(x+1,y+b,w-2,b,0xFFFF); tft.fillRect(x+1,y+b*2,w-2,h-b*2-1,0x001F);
  } else if (strcmp(country,"BEL")==0) {
    int b=w/3; tft.fillRect(x+1,y+1,b-1,h-2,0x0000); tft.fillRect(x+b,y+1,b,h-2,0xFD00); tft.fillRect(x+b*2,y+1,w-b*2-1,h-2,0xF800);
  } else if (strcmp(country,"JPN")==0) {
    tft.fillRect(x+1,y+1,w-2,h-2,0xFFFF); tft.fillCircle(x+w/2,y+h/2,h/3,0xF800);
  } else if (strcmp(country,"MAR")==0) {
    tft.fillRect(x+1,y+1,w-2,h-2,0xF800); tft.drawCircle(x+w/2,y+h/2,h/4,0x03E0);
  } else if (strcmp(country,"COL")==0) {
    int b=h/3; tft.fillRect(x+1,y+1,w-2,b*2,0xFD00); tft.fillRect(x+1,y+b*2,w-2,b/2,0x001F); tft.fillRect(x+1,y+b*2+b/2,w-2,h-b*2-b/2-1,0xF800);
  } else if (strcmp(country,"ARG")==0) {
    int b=h/3; tft.fillRect(x+1,y+1,w-2,b-1,0x7DDF); tft.fillRect(x+1,y+b,w-2,b,0xFFFF); tft.fillRect(x+1,y+b*2,w-2,h-b*2-1,0x7DDF); tft.fillCircle(x+w/2,y+h/2,b/4,0xFEE0);
  } else {
    // Generic fallback
    tft.fillRect(x+1,y+1,w-2,h-2,0x5AEB);
    tft.drawLine(x+1,y+1,x+w-2,y+h-2,0xFFFF);
  }
}

// ============================================================
// CENTERED TEXT HELPER
// ============================================================
void drawCenteredString(const char* buf, int y, int size, uint16_t color, uint16_t bg) {
  int len  = strlen(buf);
  int cw   = 6 * size;
  int x    = 160 - (len * cw) / 2;
  if (x < 16) x = 16;
  tft.setTextSize(size);
  tft.setTextColor(color, bg);
  tft.setCursor(x, y);
  tft.print(buf);
}
