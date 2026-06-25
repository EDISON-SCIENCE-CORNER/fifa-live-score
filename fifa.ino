#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ILI9341.h>

// ==========================================
// WI-FI CONFIGURATION
// ==========================================
// Enter your Wi-Fi credentials here:
const char* ssid = "edison science corner";
const char* password = "eeeeeeee";

// ==========================================
// PIN CONFIGURATION (XIAO ESP32S3 Pinout)
// ==========================================
// TFT Display control lines
#define TFT_CS   2   // Connected to D1 (GPIO 2)
#define TFT_RST  3   // Connected to D2 (GPIO 3)
#define TFT_DC   4   // Connected to D3 (GPIO 4)

// Note: SPI Hardware pins are pre-defined for Seeed Studio XIAO ESP32S3:
// SCK (Clock):  D8  (GPIO 7)
// MISO (Data):  D9  (GPIO 8)
// MOSI (Data):  D10 (GPIO 9)  --> Connect to SDI of display

// ==========================================
// DATA STRUCTURES & VARIABLES
// ==========================================
struct Match {
  char homeTeam[10];
  char awayTeam[10];
  char homeName[32];
  char awayName[32];
  char homeScore[6];
  char awayScore[6];
  char status[48];
  char state[12]; // "pre" (scheduled), "in" (live), "post" (completed)
};

struct TeamEntry {
  char abbr[10];
  char displayName[24];
  int gp;
  int wins;
  int draws;
  int losses;
  int gd;
  int pts;
};

struct GroupStanding {
  char groupName[24];
  TeamEntry teams[4];
};

#define MAX_MATCHES 15
Match matches[MAX_MATCHES];
int matchCount = 0;
int currentMatchIndex = 0;

#define MAX_GROUPS 12 // FIFA 2026 has 12 groups
GroupStanding standings[MAX_GROUPS];
int groupCount = 0;
int currentGroupIndex = 0;

// Pages System
enum Page { PAGE_LIVE, PAGE_RESULTS, PAGE_STANDINGS };
Page currentPage = PAGE_LIVE;
int currentPageIndex = 0;

// Timers
unsigned long lastFetchTime = 0;
unsigned long lastStandingsFetchTime = 0;
unsigned long lastPageChangeTime = 0;

const unsigned long fetchInterval = 30000;          // Fetch scores every 30s
const unsigned long standingsFetchInterval = 300000; // Fetch standings every 5 min
const unsigned long pageDuration = 10000;            // Cycle page views every 10s

// ==========================================
// COLOR SYSTEM (16-bit RGB565)
// ==========================================
struct Theme {
  uint16_t bg;         // Background color
  uint16_t cardBg;     // Info Card background color
  uint16_t border;     // Border / accent color
  uint16_t textMain;   // Primary text color
  uint16_t textMuted;  // Subtext / status label color
  const char* name;    // Human-readable theme name
};

// 5 premium, modern color themes
const Theme themes[] = {
  { 0x0842, 0x18C3, 0x07FF, 0xFFFF, 0x7BEF, "MIDNIGHT NEON" },
  { 0x1805, 0x280B, 0xF81F, 0xFFFF, 0xBDF7, "CYBERPUNK PURPLE" },
  { 0x000E, 0x00DF, 0x07E0, 0xEFFF, 0x867F, "OCEAN BREEZE" },
  { 0x1000, 0x3080, 0xFD00, 0xFFFE, 0xD69A, "SUNSET GOLD" },
  { 0x0100, 0x1224, 0xAFE0, 0xDFFF, 0x7BEF, "FOREST MOSS" }
};

#define NUM_THEMES (sizeof(themes) / sizeof(Theme))
int currentThemeIndex = 0;

// Initialize hardware driver
Adafruit_ILI9341 tft = Adafruit_ILI9341(TFT_CS, TFT_DC, TFT_RST);

// ==========================================
// FUNCTION PROTOTYPES
// ==========================================
void connectWiFi();
void fetchWorldCupScores();
void fetchWorldCupStandings();
void drawUI();
void drawLivePage();
void drawResultsPage();
void drawStandingsPage();
void updateDynamicContent();
void drawFlag(const char* country, int x, int y, int w, int h);
void drawCenteredString(const char* buf, int y, int size, uint16_t color, uint16_t bg);

// ==========================================
// SETUP
// ==========================================
void setup() {
  Serial.begin(115200);
  delay(1000);
  Serial.println("--- Seeed Studio XIAO ESP32S3 World Cup Dashboard ---");

  // Initialize display
  tft.begin();
  tft.setRotation(1); // Landscape mode (320x240)
  
  // Render Wi-Fi connection screen
  connectWiFi();

  // Initial data fetches
  fetchWorldCupScores();
  fetchWorldCupStandings();
  
  lastFetchTime = millis();
  lastStandingsFetchTime = millis();
  lastPageChangeTime = millis();

  // Render initial dashboard layout
  drawUI();
}

// ==========================================
// MAIN LOOP
// ==========================================
void loop() {
  unsigned long now = millis();

  // 1. Fetch scores periodically from API
  if (now - lastFetchTime >= fetchInterval) {
    fetchWorldCupScores();
    lastFetchTime = now;
  }

  // 2. Fetch standings periodically
  if (now - lastStandingsFetchTime >= standingsFetchInterval) {
    fetchWorldCupStandings();
    lastStandingsFetchTime = now;
  }

  // 3. Cycle dashboard pages every 10 seconds
  if (now - lastPageChangeTime >= pageDuration) {
    currentPageIndex = (currentPageIndex + 1) % 3;
    
    if (currentPageIndex == 0) {
      currentPage = PAGE_LIVE;
      // Cycle current match in rotation
      if (matchCount > 0) {
        currentMatchIndex = (currentMatchIndex + 1) % matchCount;
      }
    } 
    else if (currentPageIndex == 1) {
      currentPage = PAGE_RESULTS;
    } 
    else {
      currentPage = PAGE_STANDINGS;
      // Cycle current standings group
      if (groupCount > 0) {
        currentGroupIndex = (currentGroupIndex + 1) % groupCount;
      }
    }
    
    // Cycle theme as well for visual variety
    currentThemeIndex = (currentThemeIndex + 1) % NUM_THEMES;
    
    drawUI();
    lastPageChangeTime = now;
  }

  // 4. Update dynamic details (uptime, network stats)
  updateDynamicContent();

  delay(20);
}

// ==========================================
// WI-FI CONNECTION
// ==========================================
void connectWiFi() {
  tft.fillScreen(0x0842); // Midnight Background
  tft.drawRoundRect(10, 10, 300, 220, 8, 0x07FF);
  
  tft.setTextSize(2);
  tft.setTextColor(0xFFFF);
  tft.setCursor(30, 60);
  tft.print("WiFi Connection");
  
  tft.setTextSize(1);
  tft.setTextColor(0x7BEF);
  tft.setCursor(30, 100);
  tft.print("SSID: ");
  tft.print(ssid);
  
  tft.setCursor(30, 130);
  tft.print("Connecting to your local network...");

  Serial.print("Connecting to WiFi ");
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
    tft.setTextColor(0x07E0); // Green
    tft.print("Connected Successfully!");
    Serial.println("\nWiFi Connected!");
    delay(1500);
  } else {
    tft.setTextColor(0xFD00); // Orange
    tft.print("Connection Failed!");
    tft.setCursor(30, 190);
    tft.print("Running in offline Demo Mode...");
    Serial.println("\nWiFi Connection Failed! Booting in offline Demo mode.");
    delay(3000);
  }
}

// ==========================================
// TEAM LOOKUP TABLE (from worldcup26.ir/get/teams)
// Maps numeric team_id string -> FIFA code & display name
// Hardcoded to save RAM on ESP32 (avoids a second HTTP round-trip)
// ==========================================
struct TeamLookup {
  const char* id;
  const char* fifa_code;
  const char* name_en;
};

const TeamLookup teamTable[] = {
  {"1",  "MEX", "Mexico"},
  {"2",  "RSA", "S. Africa"},
  {"3",  "KOR", "S. Korea"},
  {"4",  "CZE", "Czechia"},
  {"5",  "CAN", "Canada"},
  {"6",  "BIH", "Bosnia"},
  {"7",  "QAT", "Qatar"},
  {"8",  "SUI", "Switzerland"},
  {"9",  "BRA", "Brazil"},
  {"10", "MAR", "Morocco"},
  {"11", "HAI", "Haiti"},
  {"12", "SCO", "Scotland"},
  {"13", "USA", "USA"},
  {"14", "PAR", "Paraguay"},
  {"15", "AUS", "Australia"},
  {"16", "TUR", "Turkey"},
  {"17", "GER", "Germany"},
  {"18", "CUW", "Curacao"},
  {"19", "CIV", "Ivory Coast"},
  {"20", "ECU", "Ecuador"},
  {"21", "NED", "Netherlands"},
  {"22", "JPN", "Japan"},
  {"23", "SWE", "Sweden"},
  {"24", "TUN", "Tunisia"},
  {"25", "BEL", "Belgium"},
  {"26", "EGY", "Egypt"},
  {"27", "IRN", "Iran"},
  {"28", "NZL", "New Zealand"},
  {"29", "ESP", "Spain"},
  {"30", "CPV", "Cape Verde"},
  {"31", "KSA", "Saudi Arabia"},
  {"32", "URU", "Uruguay"},
  {"33", "FRA", "France"},
  {"34", "SEN", "Senegal"},
  {"35", "IRQ", "Iraq"},
  {"36", "NOR", "Norway"},
  {"37", "ARG", "Argentina"},
  {"38", "ALG", "Algeria"},
  {"39", "AUT", "Austria"},
  {"40", "JOR", "Jordan"},
  {"41", "POR", "Portugal"},
  {"42", "COD", "DR Congo"},
  {"43", "UZB", "Uzbekistan"},
  {"44", "COL", "Colombia"},
  {"45", "ENG", "England"},
  {"46", "CRO", "Croatia"},
  {"47", "GHA", "Ghana"},
  {"48", "PAN", "Panama"}
};

const int TEAM_TABLE_SIZE = sizeof(teamTable) / sizeof(TeamLookup);

// Helper: look up FIFA code by numeric id string
const char* teamCodeById(const char* id) {
  for (int i = 0; i < TEAM_TABLE_SIZE; i++) {
    if (strcmp(teamTable[i].id, id) == 0) return teamTable[i].fifa_code;
  }
  return "??";
}

// Helper: look up display name by numeric id string
const char* teamNameById(const char* id) {
  for (int i = 0; i < TEAM_TABLE_SIZE; i++) {
    if (strcmp(teamTable[i].id, id) == 0) return teamTable[i].name_en;
  }
  return "Unknown";
}

// ==========================================
// FETCH SCORES FROM worldcup26.ir API
// Endpoint: GET https://worldcup26.ir/get/games
// JSON shape:
// { "games": [ {
//     "_id": "...",
//     "home_team": "13", "away_team": "14",
//     "home_score": 2, "away_score": 1,
//     "status": "finished",   // "scheduled", "ongoing", "finished"
//     "date": "2026-06-18T20:00:00.000Z",
//     "minute": 90
//   }, ... ]
// }
// ==========================================
void fetchWorldCupScores() {
  if (WiFi.status() != WL_CONNECTED) {
    // Offline Demo mode fallback
    matchCount = 4;
    strncpy(matches[0].homeTeam, "ARG", sizeof(matches[0].homeTeam) - 1);
    strncpy(matches[0].awayTeam, "AUT", sizeof(matches[0].awayTeam) - 1);
    strncpy(matches[0].homeName, "Argentina", sizeof(matches[0].homeName) - 1);
    strncpy(matches[0].awayName, "Austria", sizeof(matches[0].awayName) - 1);
    strncpy(matches[0].homeScore, "2", sizeof(matches[0].homeScore) - 1);
    strncpy(matches[0].awayScore, "1", sizeof(matches[0].awayScore) - 1);
    strncpy(matches[0].status, "LIVE - 76'", sizeof(matches[0].status) - 1);
    strncpy(matches[0].state, "in", sizeof(matches[0].state) - 1);

    strncpy(matches[1].homeTeam, "FRA", sizeof(matches[1].homeTeam) - 1);
    strncpy(matches[1].awayTeam, "IRQ", sizeof(matches[1].awayTeam) - 1);
    strncpy(matches[1].homeName, "France", sizeof(matches[1].homeName) - 1);
    strncpy(matches[1].awayName, "Iraq", sizeof(matches[1].awayName) - 1);
    strncpy(matches[1].homeScore, "0", sizeof(matches[1].homeScore) - 1);
    strncpy(matches[1].awayScore, "0", sizeof(matches[1].awayScore) - 1);
    strncpy(matches[1].status, "TODAY - 17:00 UTC", sizeof(matches[1].status) - 1);
    strncpy(matches[1].state, "pre", sizeof(matches[1].state) - 1);

    strncpy(matches[2].homeTeam, "NOR", sizeof(matches[2].homeTeam) - 1);
    strncpy(matches[2].awayTeam, "SEN", sizeof(matches[2].awayTeam) - 1);
    strncpy(matches[2].homeName, "Norway", sizeof(matches[2].homeName) - 1);
    strncpy(matches[2].awayName, "Senegal", sizeof(matches[2].awayName) - 1);
    strncpy(matches[2].homeScore, "0", sizeof(matches[2].homeScore) - 1);
    strncpy(matches[2].awayScore, "0", sizeof(matches[2].awayScore) - 1);
    strncpy(matches[2].status, "TODAY - 20:00 UTC", sizeof(matches[2].status) - 1);
    strncpy(matches[2].state, "pre", sizeof(matches[2].state) - 1);

    strncpy(matches[3].homeTeam, "JOR", sizeof(matches[3].homeTeam) - 1);
    strncpy(matches[3].awayTeam, "ALG", sizeof(matches[3].awayTeam) - 1);
    strncpy(matches[3].homeName, "Jordan", sizeof(matches[3].homeName) - 1);
    strncpy(matches[3].awayName, "Algeria", sizeof(matches[3].awayName) - 1);
    strncpy(matches[3].homeScore, "3", sizeof(matches[3].homeScore) - 1);
    strncpy(matches[3].awayScore, "3", sizeof(matches[3].awayScore) - 1);
    strncpy(matches[3].status, "FULL TIME", sizeof(matches[3].status) - 1);
    strncpy(matches[3].state, "post", sizeof(matches[3].state) - 1);
    return;
  }

  Serial.println("Fetching World Cup scores from worldcup26.ir...");
  HTTPClient http;
  http.begin("https://worldcup26.ir/get/games");
  http.setTimeout(8000);
  int httpCode = http.GET();

  if (httpCode == HTTP_CODE_OK) {
    String payload = http.getString();

#if ARDUINOJSON_VERSION_MAJOR >= 7
    JsonDocument doc;
#else
    DynamicJsonDocument doc(16384);
#endif

    DeserializationError error = deserializeJson(doc, payload);

    if (!error) {
      JsonArray games = doc["games"].as<JsonArray>();
      int newCount = 0;
      Match newMatches[MAX_MATCHES];

      for (JsonVariant game : games) {
        if (newCount >= MAX_MATCHES) break;

        Match& m = newMatches[newCount];
        memset(&m, 0, sizeof(Match));

        // Resolve team IDs to codes/names using lookup table
        const char* homeId = game["home_team"].as<const char*>();
        const char* awayId = game["away_team"].as<const char*>();
        strncpy(m.homeTeam, teamCodeById(homeId ? homeId : ""), sizeof(m.homeTeam) - 1);
        strncpy(m.awayTeam, teamCodeById(awayId ? awayId : ""), sizeof(m.awayTeam) - 1);
        strncpy(m.homeName, teamNameById(homeId ? homeId : ""), sizeof(m.homeName) - 1);
        strncpy(m.awayName, teamNameById(awayId ? awayId : ""), sizeof(m.awayName) - 1);

        // Scores
        int hs = game["home_score"] | 0;
        int as_ = game["away_score"] | 0;
        snprintf(m.homeScore, sizeof(m.homeScore), "%d", hs);
        snprintf(m.awayScore, sizeof(m.awayScore), "%d", as_);

        // Status: "scheduled" -> pre, "ongoing" -> in, "finished" -> post
        const char* st = game["status"].as<const char*>();
        if (st == nullptr || strcmp(st, "scheduled") == 0) {
          strncpy(m.state, "pre", sizeof(m.state) - 1);
          // Use date for display
          const char* dateStr = game["date"].as<const char*>();
          if (dateStr && strlen(dateStr) >= 16) {
            // Format: "2026-06-18T20:00:00.000Z" -> show "18 Jun 20:00"
            char mon[4] = {};
            int day = 0, hour = 0, min = 0;
            sscanf(dateStr, "%*d-%*d-%dT%d:%d", &day, &hour, &min);
            snprintf(m.status, sizeof(m.status), "%02d - %02d:%02dUTC", day, hour, min);
          } else {
            strncpy(m.status, "UPCOMING", sizeof(m.status) - 1);
          }
        } else if (strcmp(st, "ongoing") == 0) {
          strncpy(m.state, "in", sizeof(m.state) - 1);
          int minute = game["minute"] | 0;
          if (minute > 0) {
            snprintf(m.status, sizeof(m.status), "LIVE - %d'", minute);
          } else {
            strncpy(m.status, "LIVE", sizeof(m.status) - 1);
          }
        } else { // "finished"
          strncpy(m.state, "post", sizeof(m.state) - 1);
          strncpy(m.status, "FULL TIME", sizeof(m.status) - 1);
        }

        newCount++;
      }

      // Only commit on success
      matchCount = newCount;
      memcpy(matches, newMatches, sizeof(Match) * matchCount);
      // Bound-check currentMatchIndex
      if (matchCount > 0) currentMatchIndex = currentMatchIndex % matchCount;
      else currentMatchIndex = 0;

      Serial.print("Synced matches: ");
      Serial.println(matchCount);
    } else {
      Serial.print("Scores parse error: ");
      Serial.println(error.c_str());
    }
  } else {
    Serial.print("Scores HTTP error: ");
    Serial.println(httpCode);
  }
  http.end();
}

// ==========================================
// FETCH STANDINGS FROM worldcup26.ir API
// Endpoint: GET https://worldcup26.ir/get/groups
// JSON shape:
// { "groups": [ {
//     "name": "A",
//     "teams": [ {
//       "team_id": "1",
//       "mp": "2", "w": "2", "d": "0", "l": "0",
//       "gf": "3", "ga": "0", "gd": "3", "pts": "6"
//     }, ... ]
//   }, ... ]
// }
// ==========================================
void fetchWorldCupStandings() {
  if (WiFi.status() != WL_CONNECTED) {
    // Offline Demo fallback
    groupCount = 3;

    strcpy(standings[0].groupName, "Group A");
    strcpy(standings[0].teams[0].abbr, "MEX");  strcpy(standings[0].teams[0].displayName, "Mexico");
    standings[0].teams[0].gp=2; standings[0].teams[0].wins=2; standings[0].teams[0].draws=0; standings[0].teams[0].losses=0; standings[0].teams[0].gd=3; standings[0].teams[0].pts=6;
    strcpy(standings[0].teams[1].abbr, "KOR");  strcpy(standings[0].teams[1].displayName, "S. Korea");
    standings[0].teams[1].gp=2; standings[0].teams[1].wins=1; standings[0].teams[1].draws=0; standings[0].teams[1].losses=1; standings[0].teams[1].gd=0; standings[0].teams[1].pts=3;
    strcpy(standings[0].teams[2].abbr, "CZE");  strcpy(standings[0].teams[2].displayName, "Czechia");
    standings[0].teams[2].gp=2; standings[0].teams[2].wins=0; standings[0].teams[2].draws=1; standings[0].teams[2].losses=1; standings[0].teams[2].gd=-1; standings[0].teams[2].pts=1;
    strcpy(standings[0].teams[3].abbr, "RSA");  strcpy(standings[0].teams[3].displayName, "S. Africa");
    standings[0].teams[3].gp=2; standings[0].teams[3].wins=0; standings[0].teams[3].draws=1; standings[0].teams[3].losses=1; standings[0].teams[3].gd=-2; standings[0].teams[3].pts=1;

    strcpy(standings[1].groupName, "Group B");
    strcpy(standings[1].teams[0].abbr, "CAN");  strcpy(standings[1].teams[0].displayName, "Canada");
    standings[1].teams[0].gp=2; standings[1].teams[0].wins=1; standings[1].teams[0].draws=1; standings[1].teams[0].losses=0; standings[1].teams[0].gd=6; standings[1].teams[0].pts=4;
    strcpy(standings[1].teams[1].abbr, "SUI");  strcpy(standings[1].teams[1].displayName, "Switzerland");
    standings[1].teams[1].gp=2; standings[1].teams[1].wins=1; standings[1].teams[1].draws=1; standings[1].teams[1].losses=0; standings[1].teams[1].gd=3; standings[1].teams[1].pts=4;
    strcpy(standings[1].teams[2].abbr, "BIH");  strcpy(standings[1].teams[2].displayName, "Bosnia");
    standings[1].teams[2].gp=2; standings[1].teams[2].wins=0; standings[1].teams[2].draws=1; standings[1].teams[2].losses=1; standings[1].teams[2].gd=-3; standings[1].teams[2].pts=1;
    strcpy(standings[1].teams[3].abbr, "QAT");  strcpy(standings[1].teams[3].displayName, "Qatar");
    standings[1].teams[3].gp=2; standings[1].teams[3].wins=0; standings[1].teams[3].draws=1; standings[1].teams[3].losses=1; standings[1].teams[3].gd=-6; standings[1].teams[3].pts=1;

    strcpy(standings[2].groupName, "Group C");
    strcpy(standings[2].teams[0].abbr, "BRA");  strcpy(standings[2].teams[0].displayName, "Brazil");
    standings[2].teams[0].gp=2; standings[2].teams[0].wins=1; standings[2].teams[0].draws=1; standings[2].teams[0].losses=0; standings[2].teams[0].gd=3; standings[2].teams[0].pts=4;
    strcpy(standings[2].teams[1].abbr, "MAR");  strcpy(standings[2].teams[1].displayName, "Morocco");
    standings[2].teams[1].gp=2; standings[2].teams[1].wins=1; standings[2].teams[1].draws=1; standings[2].teams[1].losses=0; standings[2].teams[1].gd=1; standings[2].teams[1].pts=4;
    strcpy(standings[2].teams[2].abbr, "SCO");  strcpy(standings[2].teams[2].displayName, "Scotland");
    standings[2].teams[2].gp=2; standings[2].teams[2].wins=1; standings[2].teams[2].draws=0; standings[2].teams[2].losses=1; standings[2].teams[2].gd=0; standings[2].teams[2].pts=3;
    strcpy(standings[2].teams[3].abbr, "HAI");  strcpy(standings[2].teams[3].displayName, "Haiti");
    standings[2].teams[3].gp=2; standings[2].teams[3].wins=0; standings[2].teams[3].draws=0; standings[2].teams[3].losses=2; standings[2].teams[3].gd=-4; standings[2].teams[3].pts=0;
    return;
  }

  Serial.println("Fetching group standings from worldcup26.ir...");
  HTTPClient http;
  http.begin("https://worldcup26.ir/get/groups");
  http.setTimeout(8000);
  int httpCode = http.GET();

  if (httpCode == HTTP_CODE_OK) {
    String payload = http.getString();

#if ARDUINOJSON_VERSION_MAJOR >= 7
    JsonDocument doc;
#else
    DynamicJsonDocument doc(8192);
#endif

    DeserializationError error = deserializeJson(doc, payload);

    if (!error) {
      JsonArray groups = doc["groups"].as<JsonArray>();
      int newGroupCount = 0;
      GroupStanding newStandings[MAX_GROUPS];
      memset(newStandings, 0, sizeof(newStandings));

      for (JsonVariant group : groups) {
        if (newGroupCount >= MAX_GROUPS) break;

        GroupStanding& gs = newStandings[newGroupCount];
        const char* gname = group["name"].as<const char*>();
        snprintf(gs.groupName, sizeof(gs.groupName), "Group %s", gname ? gname : "?");

        JsonArray teams = group["teams"].as<JsonArray>();
        int teamIdx = 0;

        for (JsonVariant t : teams) {
          if (teamIdx >= 4) break;
          TeamEntry& te = gs.teams[teamIdx];

          const char* tid = t["team_id"].as<const char*>();
          strncpy(te.abbr, teamCodeById(tid ? tid : ""), sizeof(te.abbr) - 1);
          strncpy(te.displayName, teamNameById(tid ? tid : ""), sizeof(te.displayName) - 1);

          // Stats come as strings in this API
          te.gp     = atoi(t["mp"] | "0");
          te.wins   = atoi(t["w"]  | "0");
          te.draws  = atoi(t["d"]  | "0");
          te.losses = atoi(t["l"]  | "0");
          te.gd     = atoi(t["gd"] | "0");
          te.pts    = atoi(t["pts"]| "0");

          teamIdx++;
        }
        newGroupCount++;
      }

      // Sort teams within each group by pts desc, then gd desc
      for (int g = 0; g < newGroupCount; g++) {
        GroupStanding& gs = newStandings[g];
        int count = 4;
        for (int i = 0; i < count - 1; i++) {
          for (int j = i + 1; j < count; j++) {
            bool swap = (gs.teams[i].pts < gs.teams[j].pts) ||
                        (gs.teams[i].pts == gs.teams[j].pts && gs.teams[i].gd < gs.teams[j].gd);
            if (swap) {
              TeamEntry tmp = gs.teams[i];
              gs.teams[i] = gs.teams[j];
              gs.teams[j] = tmp;
            }
          }
        }
      }

      // Commit only on full success
      groupCount = newGroupCount;
      memcpy(standings, newStandings, sizeof(GroupStanding) * groupCount);
      if (groupCount > 0) currentGroupIndex = currentGroupIndex % groupCount;
      else currentGroupIndex = 0;

      Serial.print("Synced standings groups: ");
      Serial.println(groupCount);
    } else {
      Serial.print("Standings parse error: ");
      Serial.println(error.c_str());
    }
  } else {
    Serial.print("Standings HTTP error: ");
    Serial.println(httpCode);
  }
  http.end();
}

// ==========================================
// MAIN UI DRAW ROUTER
// ==========================================
void drawUI() {
  const Theme& activeTheme = themes[currentThemeIndex];

  // 1. Clear background
  tft.fillScreen(activeTheme.bg);

  // 2. Draw outer decorative bezel lines
  tft.drawRoundRect(4, 4, 312, 232, 8, activeTheme.border);
  tft.drawRoundRect(5, 5, 310, 230, 8, activeTheme.border);

  // 3. Draw Header Title Bar
  tft.setTextSize(1);
  tft.setTextColor(activeTheme.textMuted);
  tft.setCursor(16, 16);
  
  if (currentPage == PAGE_LIVE) {
    tft.print("WORLD CUP - TODAY'S FIXTURES");
  } else if (currentPage == PAGE_RESULTS) {
    tft.print("WORLD CUP - RECENT RESULTS");
  } else {
    char headerStandings[32];
    if (groupCount > 0) {
      snprintf(headerStandings, sizeof(headerStandings), "WORLD CUP - %s STANDINGS", standings[currentGroupIndex].groupName);
    } else {
      strcpy(headerStandings, "WORLD CUP - GROUP STANDINGS");
    }
    tft.print(headerStandings);
  }
  
  // Draw Wi-Fi status dot
  if (WiFi.status() == WL_CONNECTED) {
    tft.fillCircle(296, 19, 4, 0x07E0); // Green dot
  } else {
    tft.fillCircle(296, 19, 4, 0xF800); // Red dot
  }
  tft.drawFastHLine(12, 28, 296, activeTheme.border);

  // 4. Render Page-Specific Content in the Center Area
  if (currentPage == PAGE_LIVE) {
    drawLivePage();
  } else if (currentPage == PAGE_RESULTS) {
    drawResultsPage();
  } else {
    drawStandingsPage();
  }

  // 5. Draw Bottom Info Panels
  int statusY = 168;
  int statusH = 56;
  
  // Left Bottom Card: Match/Group index info
  tft.fillRoundRect(16, statusY, 138, statusH, 6, activeTheme.cardBg);
  tft.drawRoundRect(16, statusY, 138, statusH, 6, activeTheme.border);
  
  tft.setTextSize(1);
  tft.setTextColor(activeTheme.textMuted);
  tft.setCursor(24, statusY + 12);
  tft.print("VIEW STATE:");
  
  tft.setTextColor(activeTheme.textMain);
  tft.setCursor(24, statusY + 30);
  
  if (currentPage == PAGE_LIVE) {
    if (matchCount > 0) {
      char matchIndexStr[16];
      snprintf(matchIndexStr, sizeof(matchIndexStr), "MATCH %d OF %d", currentMatchIndex + 1, matchCount);
      tft.print(matchIndexStr);
    } else {
      tft.print("0 MATCHES");
    }
  } 
  else if (currentPage == PAGE_RESULTS) {
    tft.print("MATCH RESULTS");
  } 
  else {
    if (groupCount > 0) {
      char groupIndexStr[16];
      snprintf(groupIndexStr, sizeof(groupIndexStr), "GROUP %d OF %d", currentGroupIndex + 1, groupCount);
      tft.print(groupIndexStr);
    } else {
      tft.print("0 GROUPS");
    }
  }

  // Right Bottom Card: Network Info / Last update
  tft.fillRoundRect(166, statusY, 138, statusH, 6, activeTheme.cardBg);
  tft.drawRoundRect(166, statusY, 138, statusH, 6, activeTheme.border);
  
  tft.setTextSize(1);
  tft.setTextColor(activeTheme.textMuted);
  tft.setCursor(174, statusY + 12);
  tft.print("NETWORK STATE:");
  
  tft.setTextColor(activeTheme.textMain);
  tft.setCursor(174, statusY + 30);
  if (WiFi.status() == WL_CONNECTED) {
    tft.print("ONLINE (WiFi)");
  } else {
    tft.print("DEMO MODE");
  }
}

// ==========================================
// PAGE 1: TODAY'S MATCHES
// ==========================================
void drawLivePage() {
  const Theme& activeTheme = themes[currentThemeIndex];
  int cardY = 38;
  
  tft.fillRoundRect(16, cardY, 288, 120, 6, activeTheme.cardBg);
  tft.drawRoundRect(16, cardY, 288, 120, 6, activeTheme.border);

  if (matchCount == 0) {
    drawCenteredString("NO ACTIVE GAMES", cardY + 36, 2, activeTheme.textMain, activeTheme.cardBg);
    drawCenteredString("Check World Cup fixtures later", cardY + 70, 1, activeTheme.textMuted, activeTheme.cardBg);
  } else {
    const Match& m = matches[currentMatchIndex];

    // Left Team Flag (30x20)
    drawFlag(m.homeTeam, 32, cardY + 22, 30, 20);

    // Left Team Abbreviation (Size 3)
    tft.setTextSize(3);
    tft.setTextColor(activeTheme.textMain, activeTheme.cardBg);
    tft.setCursor(68, cardY + 22);
    tft.print(m.homeTeam);

    // Left Team Full Name (Size 1)
    int homeNameX = 64 - (strlen(m.homeName) * 6) / 2;
    if (homeNameX < 20) homeNameX = 20;
    tft.setTextSize(1);
    tft.setTextColor(activeTheme.textMuted, activeTheme.cardBg);
    tft.setCursor(homeNameX, cardY + 62);
    tft.print(m.homeName);

    // Right Team Flag (30x20)
    drawFlag(m.awayTeam, 258, cardY + 22, 30, 20);

    // Right Team Abbreviation (Size 3)
    tft.setTextSize(3);
    tft.setTextColor(activeTheme.textMain, activeTheme.cardBg);
    tft.setCursor(202, cardY + 22);
    tft.print(m.awayTeam);

    // Right Team Full Name (Size 1)
    int awayNameX = 256 - (strlen(m.awayName) * 6) / 2;
    if (awayNameX < 166) awayNameX = 166;
    tft.setTextSize(1);
    tft.setTextColor(activeTheme.textMuted, activeTheme.cardBg);
    tft.setCursor(awayNameX, cardY + 62);
    tft.print(m.awayName);

    // Center Score / VS
    if (strcmp(m.state, "pre") == 0) {
      drawCenteredString("VS", cardY + 24, 3, activeTheme.border, activeTheme.cardBg);
    } else {
      char scoreStr[16];
      snprintf(scoreStr, sizeof(scoreStr), "%s-%s", m.homeScore, m.awayScore);
      drawCenteredString(scoreStr, cardY + 22, 3, activeTheme.textMain, activeTheme.cardBg);
    }

    // Match Status Badge
    drawCenteredString(m.status, cardY + 86, 1, activeTheme.border, activeTheme.cardBg);
  }
}

// ==========================================
// PAGE 2: RECENT RESULTS
// ==========================================
void drawResultsPage() {
  const Theme& activeTheme = themes[currentThemeIndex];
  int cardY = 38;
  
  tft.fillRoundRect(16, cardY, 288, 120, 6, activeTheme.cardBg);
  tft.drawRoundRect(16, cardY, 288, 120, 6, activeTheme.border);

  // Filter completed matches
  int completedIndices[MAX_MATCHES];
  int completedCount = 0;
  
  for (int i = 0; i < matchCount; i++) {
    if (strcmp(matches[i].state, "post") == 0) {
      completedIndices[completedCount++] = i;
    }
  }

  if (completedCount == 0) {
    drawCenteredString("NO RECENT RESULTS", cardY + 36, 2, activeTheme.textMain, activeTheme.cardBg);
    drawCenteredString("Today's games have not finished yet", cardY + 70, 1, activeTheme.textMuted, activeTheme.cardBg);
  } else {
    // Show up to 4 completed matches
    int limit = (completedCount > 4) ? 4 : completedCount;
    int rowY = cardY + 12;
    
    for (int i = 0; i < limit; i++) {
      const Match& m = matches[completedIndices[i]];
      
      // Home Flag (16x11)
      drawFlag(m.homeTeam, 24, rowY - 1, 16, 11);
      
      // Home Code
      tft.setTextSize(1);
      tft.setTextColor(activeTheme.textMain, activeTheme.cardBg);
      tft.setCursor(46, rowY + 1);
      tft.print(m.homeTeam);
      
      // Score
      char scoreStr[16];
      snprintf(scoreStr, sizeof(scoreStr), "%s - %s", m.homeScore, m.awayScore);
      tft.setTextSize(1);
      tft.setTextColor(activeTheme.textMain, activeTheme.cardBg);
      int scoreX = 160 - (strlen(scoreStr) * 6) / 2;
      tft.setCursor(scoreX - 15, rowY + 1);
      tft.print(scoreStr);
      
      // FT indicator
      tft.setTextColor(activeTheme.border, activeTheme.cardBg);
      tft.setCursor(185, rowY + 1);
      tft.print("FT");
      
      // Away Code
      tft.setTextColor(activeTheme.textMain, activeTheme.cardBg);
      tft.setCursor(224, rowY + 1);
      tft.print(m.awayTeam);
      
      // Away Flag (16x11)
      drawFlag(m.awayTeam, 280, rowY - 1, 16, 11);
      
      rowY += 25;
    }
  }
}

// ==========================================
// PAGE 3: GROUP STANDINGS
// ==========================================
void drawStandingsPage() {
  const Theme& activeTheme = themes[currentThemeIndex];
  int cardY = 38;
  
  tft.fillRoundRect(16, cardY, 288, 120, 6, activeTheme.cardBg);
  tft.drawRoundRect(16, cardY, 288, 120, 6, activeTheme.border);

  if (groupCount == 0) {
    drawCenteredString("NO STANDINGS DATA", cardY + 36, 2, activeTheme.textMain, activeTheme.cardBg);
    drawCenteredString("Standings are loading...", cardY + 70, 1, activeTheme.textMuted, activeTheme.cardBg);
  } else {
    const GroupStanding& gs = standings[currentGroupIndex];
    
    // Draw Table Headers
    tft.setTextSize(1);
    tft.setTextColor(activeTheme.textMuted, activeTheme.cardBg);
    tft.setCursor(22, cardY + 10);  tft.print("P");
    tft.setCursor(64, cardY + 10);  tft.print("TEAM");
    tft.setCursor(130, cardY + 10); tft.print("GP");
    tft.setCursor(154, cardY + 10); tft.print("W");
    tft.setCursor(178, cardY + 10); tft.print("D");
    tft.setCursor(202, cardY + 10); tft.print("L");
    tft.setCursor(230, cardY + 10); tft.print("GD");
    tft.setCursor(266, cardY + 10); tft.print("PTS");

    // Divider line
    tft.drawFastHLine(20, cardY + 22, 280, activeTheme.border);

    // Draw the 4 teams
    int rowY = cardY + 28;
    for (int i = 0; i < 4; i++) {
      const TeamEntry& te = gs.teams[i];
      
      // Position index
      tft.setTextSize(1);
      tft.setTextColor(activeTheme.textMuted, activeTheme.cardBg);
      tft.setCursor(22, rowY + 2);
      tft.print(i + 1);

      // Flag (16x11)
      drawFlag(te.abbr, 40, rowY + 1, 16, 11);

      // Team Abbr
      tft.setTextColor(activeTheme.textMain, activeTheme.cardBg);
      tft.setCursor(64, rowY + 2);
      tft.print(te.abbr);

      // Stats
      tft.setCursor(130, rowY + 2); tft.print(te.gp);
      tft.setCursor(154, rowY + 2); tft.print(te.wins);
      tft.setCursor(178, rowY + 2); tft.print(te.draws);
      tft.setCursor(202, rowY + 2); tft.print(te.losses);
      
      tft.setCursor(230, rowY + 2);
      if (te.gd > 0) tft.print("+");
      tft.print(te.gd);
      
      // Highlight Points in Accent/Border Color
      tft.setTextColor(activeTheme.border, activeTheme.cardBg);
      tft.setCursor(266, rowY + 2); 
      tft.print(te.pts);
      
      rowY += 22;
    }
  }
}

// ==========================================
// UPDATE DYNAMIC INFO (UPTIME/SYNC)
// ==========================================
void updateDynamicContent() {
  const Theme& activeTheme = themes[currentThemeIndex];
  static unsigned long lastUptimeDraw = 0;
  unsigned long now = millis();

  // Update once per second
  if (now - lastUptimeDraw >= 1000) {
    lastUptimeDraw = now;
    int statusY = 168;
    
    // Draw Uptime text at bottom of left card
    tft.setTextSize(1);
    tft.setTextColor(activeTheme.textMuted, activeTheme.cardBg);
    tft.setCursor(24, statusY + 44);
    tft.print("UP: ");
    tft.setTextColor(activeTheme.textMain, activeTheme.cardBg);
    
    char upStr[16];
    snprintf(upStr, sizeof(upStr), "%lus  ", now / 1000);
    tft.print(upStr);

    // Draw last update time info at bottom of right card
    tft.setTextColor(activeTheme.textMuted, activeTheme.cardBg);
    tft.setCursor(174, statusY + 44);
    tft.print("REFRESH: ");
    tft.setTextColor(activeTheme.textMain, activeTheme.cardBg);
    
    char refreshStr[16];
    if (WiFi.status() == WL_CONNECTED) {
      unsigned long secondsSinceFetch = (now - lastFetchTime) / 1000;
      snprintf(refreshStr, sizeof(refreshStr), "%lus ago  ", secondsSinceFetch);
    } else {
      tft.print("OFFLINE  ");
      return;
    }
    tft.print(refreshStr);
  }
}

// ==========================================
// COUNTRY VECTOR FLAGS RENDER ENGINE
// ==========================================
void drawFlag(const char* country, int x, int y, int w, int h) {
  // Outline border
  tft.drawRect(x, y, w, h, 0x5AEB); // Dark grey border
  
  // Fill base background (White by default to avoid bleed)
  tft.fillRect(x + 1, y + 1, w - 2, h - 2, 0xFFFF);
  
  if (strcmp(country, "ARG") == 0) {
    int band = h / 3;
    tft.fillRect(x + 1, y + 1, w - 2, band - 1, 0x7DDF); // Light Blue
    tft.fillRect(x + 1, y + band, w - 2, band, 0xFFFF); // White
    tft.fillRect(x + 1, y + band * 2, w - 2, h - band * 2 - 1, 0x7DDF); // Light Blue
    tft.fillCircle(x + w / 2, y + h / 2, band / 4, 0xFEE0); // Yellow Sun
  }
  else if (strcmp(country, "AUT") == 0) {
    int band = h / 3;
    tft.fillRect(x + 1, y + 1, w - 2, band - 1, 0xF800); // Red
    tft.fillRect(x + 1, y + band, w - 2, band, 0xFFFF); // White
    tft.fillRect(x + 1, y + band * 2, w - 2, h - band * 2 - 1, 0xF800); // Red
  }
  else if (strcmp(country, "FRA") == 0) {
    int band = w / 3;
    tft.fillRect(x + 1, y + 1, band - 1, h - 2, 0x001F); // Blue
    tft.fillRect(x + band, y + 1, band, h - 2, 0xFFFF); // White
    tft.fillRect(x + band * 2, y + 1, w - band * 2 - 1, h - 2, 0xF800); // Red
  }
  else if (strcmp(country, "GER") == 0) {
    int band = h / 3;
    tft.fillRect(x + 1, y + 1, w - 2, band - 1, 0x0000); // Black
    tft.fillRect(x + 1, y + band, w - 2, band, 0xF800); // Red
    tft.fillRect(x + 1, y + band * 2, w - 2, h - band * 2 - 1, 0xFD00); // Gold
  }
  else if (strcmp(country, "ESP") == 0) {
    int band = h / 4;
    tft.fillRect(x + 1, y + 1, w - 2, band - 1, 0xF800); // Red
    tft.fillRect(x + 1, y + band, w - 2, band * 2, 0xFD00); // Yellow
    tft.fillRect(x + 1, y + band * 3, w - 2, h - band * 3 - 1, 0xF800); // Red
    tft.fillRect(x + w / 4, y + band + 2, 2, band, 0xF800); // Coat of arms dot
  }
  else if (strcmp(country, "ITA") == 0) {
    int band = w / 3;
    tft.fillRect(x + 1, y + 1, band - 1, h - 2, 0x03E0); // Green
    tft.fillRect(x + band, y + 1, band, h - 2, 0xFFFF); // White
    tft.fillRect(x + band * 2, y + 1, w - band * 2 - 1, h - 2, 0xF800); // Red
  }
  else if (strcmp(country, "MEX") == 0) {
    int band = w / 3;
    tft.fillRect(x + 1, y + 1, band - 1, h - 2, 0x03E0); // Green
    tft.fillRect(x + band, y + 1, band, h - 2, 0xFFFF); // White
    tft.fillRect(x + band * 2, y + 1, w - band * 2 - 1, h - 2, 0xF800); // Red
    tft.fillRect(x + band + band/2 - 1, y + h/2 - 1, 3, 3, 0x7BEF); // Brown emblem dot
  }
  else if (strcmp(country, "POL") == 0) {
    tft.fillRect(x + 1, y + 1, w - 2, h/2 - 1, 0xFFFF); // White
    tft.fillRect(x + 1, y + h/2, w - 2, h - h/2 - 1, 0xF800); // Red
  }
  else if (strcmp(country, "BRA") == 0) {
    tft.fillRect(x + 1, y + 1, w - 2, h - 2, 0x03E0); // Green
    tft.fillTriangle(x + w/2, y + 2, x + 2, y + h/2, x + w - 2, y + h/2, 0xFD00);
    tft.fillTriangle(x + w/2, y + h - 2, x + 2, y + h/2, x + w - 2, y + h/2, 0xFD00);
    tft.fillCircle(x + w/2, y + h/2, h/5, 0x001F); // Blue disc
  }
  else if (strcmp(country, "NOR") == 0) {
    tft.fillRect(x + 1, y + 1, w - 2, h - 2, 0xF800); // Red
    tft.fillRect(x + w/3 - 1, y + 1, 3, h - 2, 0xFFFF); // White cross V
    tft.fillRect(x + 1, y + h/2 - 1, w - 2, 3, 0xFFFF); // White cross H
    tft.fillRect(x + w/3, y + 1, 1, h - 2, 0x001F); // Blue V
    tft.fillRect(x + 1, y + h/2, w - 2, 1, 0x001F); // Blue H
  }
  else if (strcmp(country, "SEN") == 0) {
    int band = w / 3;
    tft.fillRect(x + 1, y + 1, band - 1, h - 2, 0x03E0); // Green
    tft.fillRect(x + band, y + 1, band, h - 2, 0xFD00); // Yellow
    tft.fillRect(x + band * 2, y + 1, w - band * 2 - 1, h - 2, 0xF800); // Red
    tft.fillCircle(x + band + band/2, y + h/2, 2, 0x03E0); // Green star
  }
  else if (strcmp(country, "ALG") == 0) {
    tft.fillRect(x + 1, y + 1, w/2 - 1, h - 2, 0x03E0); // Green
    tft.fillRect(x + w/2, y + 1, w - w/2 - 1, h - 2, 0xFFFF); // White
    tft.fillCircle(x + w/2, y + h/2, h/4, 0xF800); // Red crescent
    tft.fillCircle(x + w/2 + 2, y + h/2, h/4 - 1, 0xFFFF); // White cut
    tft.fillCircle(x + w/2 + 1, y + h/2, 2, 0xF800); // Red star
  }
  else if (strcmp(country, "JOR") == 0) {
    int band = h / 3;
    tft.fillRect(x + 1, y + 1, w - 2, band - 1, 0x0000); // Black
    tft.fillRect(x + 1, y + band, w - 2, band, 0xFFFF); // White
    tft.fillRect(x + 1, y + band * 2, w - 2, h - band * 2 - 1, 0x03E0); // Green
    tft.fillTriangle(x + 1, y + 1, x + w/3, y + h/2, x + 1, y + h - 2, 0xF800); // Red hoist
    tft.fillCircle(x + w/10, y + h/2, 1, 0xFFFF); // White star
  }
  else if (strcmp(country, "IRQ") == 0) {
    int band = h / 3;
    tft.fillRect(x + 1, y + 1, w - 2, band - 1, 0xF800); // Red
    tft.fillRect(x + 1, y + band, w - 2, band, 0xFFFF); // White
    tft.fillRect(x + 1, y + band * 2, w - 2, h - band * 2 - 1, 0x0000); // Black
    tft.fillRect(x + w/2 - 2, y + band + 2, 4, h/3 - 4, 0x03E0); // Green symbol
  }
  else if (strcmp(country, "CZE") == 0) {
    tft.fillRect(x + 1, y + 1, w - 2, h/2 - 1, 0xFFFF); // White
    tft.fillRect(x + 1, y + h/2, w - 2, h - h/2 - 1, 0xF800); // Red
    tft.fillTriangle(x + 1, y + 1, x + w/2, y + h/2, x + 1, y + h - 2, 0x001F); // Blue hoist
  }
  else if (strcmp(country, "KOR") == 0) {
    tft.fillRect(x + 1, y + 1, w - 2, h - 2, 0xFFFF); // White
    tft.fillCircle(x + w/2, y + h/2, h/4, 0xF800); // Red top
    tft.fillRect(x + w/2 - h/4, y + h/2, h/2, 2, 0x001F); // Blue line
    tft.fillCircle(x + w/2, y + h/2 + 2, 2, 0x001F); // Blue dot
  }
  else if (strcmp(country, "RSA") == 0) {
    tft.fillRect(x + 1, y + 1, w - 2, h/2 - 1, 0xF800); // Red
    tft.fillRect(x + 1, y + h/2, w - 2, h - h/2 - 1, 0x001F); // Blue
    tft.fillRect(x + 1, y + h/2 - 1, w - 2, 2, 0xFFFF); // White
    tft.fillTriangle(x + 1, y + 1, x + w/2, y + h/2, x + 1, y + h - 2, 0x03E0); // Green
    tft.drawTriangle(x + 1, y + 1, x + w/2 + 1, y + h/2, x + 1, y + h - 2, 0xFD00); // Yellow
  }
  else {
    // Generic / Fallback Flag: striped grey and white
    tft.fillRect(x + 1, y + 1, w - 2, h - 2, 0x5AEB);
    tft.drawLine(x + 1, y + 1, x + w - 2, y + h - 2, 0xFFFF);
  }
}

// ==========================================
// STRING CENTERING HELPER
// ==========================================
void drawCenteredString(const char* buf, int y, int size, uint16_t color, uint16_t bg) {
  int len = strlen(buf);
  int charWidth = 6 * size;
  int x = 160 - (len * charWidth) / 2;
  if (x < 16) x = 16; // Bound limits
  tft.setTextSize(size);
  tft.setTextColor(color, bg);
  tft.setCursor(x, y);
  tft.print(buf);
}
