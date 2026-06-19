/* ----------------------------------------------------------------------
Display mit Double-Buffering und wechselnder Wetter-/Datumsanzeige.
Netzwerkverbindung über WLAN.
Datum und Uhrzeit werden von NTP-Server aufgerufen.
Anzeige der Live-Wetterdaten über Open-Meteo API und ArduinoJson
------------------------------------------------------------------------- */

#include <Adafruit_Protomatter.h> // Für die Nutzung des PixelArrays
#include <WiFi.h>                 // Für die Netzwerkverbindung
#include <HTTPClient.h>           // Für den Internet-Abruf
#include <ArduinoJson.h>          // Für das Parsen der Wetterdaten
#include <time.h>

// Größe der Pixel-Matrix
const int MATRIX_BREITE = 64;
const int MATRIX_HOEHE  = 32;

// WLAN-Zugangsdaten
const char* ssid       = "MagentaWLAN-KU9E";
const char* password   = "25524970457413189695";

// NTP-Server Einstellungen
const char* ntpServer          = "pool.ntp.org";
const long  gmtOffset_sec      = 3600;  
const int   daylightOffset_sec = 3600;  

// Geografische Koordinaten für Niederkassel
const float LATITUDE  = 50.8167;
const float LONGITUDE = 7.0333;

// Abruf-Intervall für das Wetter: 30 Minuten (30 * 60 * 1000 ms)
const unsigned long WETTER_INTERVALL = 1800000; 
unsigned long letzterWetterAbruf     = 0;

// Farben (RGB565-Format)
const uint16_t schwarz     = 0x0000;
const uint16_t weiss       = 0xFFFF;
const uint16_t hellgrau    = 0x9713; 
const uint16_t mittelgrau  = 0x6B4D; 
const uint16_t dunkelgrau  = 0x1CE7;
const uint16_t rot         = 0xF800;
const uint16_t gruen       = 0x07E0;
const uint16_t gelb        = 0xFFE0;
const uint16_t blau        = 0x001F;
const uint16_t mittelblau  = 0x0010;
const uint16_t cyan        = 0x03EF;
const uint16_t orange      = 0xFD20;
const uint16_t violett     = 0x801F;

// Matrix-Konfiguration
uint8_t rgbPins[]  = {42, 40, 41, 38, 37, 39};
uint8_t addrPins[] = {45, 36, 48, 35, 21};
uint8_t clockPin   = 2;
uint8_t latchPin   = 47;
uint8_t oePin      = 14;

Adafruit_Protomatter matrix(
  MATRIX_BREITE, 
  4, // Bit pro Farbkanal
  1, // Ein Pixelboard
  rgbPins, 4, addrPins, clockPin, latchPin, oePin, 
  true); // Double-Buffering AKTIVIERT

// Variablen für die Anzeige-Steuerung
unsigned long letzteAnzeigeUmschaltung = 0;
const unsigned long ANZEIGE_INTERVALL = 7000; // Alle 7 Sekunden wechseln
int anzeigeModus = 0; // 0 = Datum/Wochentag, 1 = Wetter Heute, 2 = Wetter Morgen...

// Reale Wetter-Variablen (werden von der API befüllt)
float tempHeute = 0.0;
String wetterHeute = "Lade...";

// Arrays für die Vorhersage (Index 0 = Morgen, Index 1 = Übermorgen)
String fcastZustand[2] = {"Lade...", "Lade..."};
int fcastMin[2] = {0, 0};
int fcastMax[2] = {0, 0};

/**
 * Übersetzt den numerischen WMO-Wettercode von Open-Meteo in deinen Anzeigetext.
 * @param code Der WMO-Wettercode (0-99)
 * @return Ein prägnanter Text für das Display ("Sonnig", "Wolkig", "Regen")
 */
const char* translateWmoCode(int code) {
  if (code == 0) return "Sonnig";
  if (code >= 1 && code <= 3) return "Wolkig";
  if (code >= 51 && code <= 67) return "Regen";
  if (code >= 80 && code <= 82) return "Regen"; // Regenschauer
  return "Wolkig"; // Fallback
}

/**
 * Holt die aktuellen Wetterdaten sowie die 2-Tages-Vorhersage via HTTP-GET 
 * von Open-Meteo und parst das JSON-Ergebnis in die globalen Variablen.
 *
 * Die Abfrage des Wettercodes kann über die Weather Forecast API (unten auf
 * der Seite https://open-meteo.com/) generiert werden. Es handelt sich um
 * einen REST-Aufruf.
 */
void updateWeather() {
  if (WiFi.status() != WL_CONNECTED) return;

  HTTPClient http;
  char url[200];
  // Wir fordern aktuelle Werte (current) sowie die tägliche Vorhersage (daily) an
  snprintf(url, sizeof(url), 
    "http://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f&current=temperature_2m,weather_code&daily=weather_code,temperature_2m_max,temperature_2m_min&timezone=Europe/Berlin", 
    LATITUDE, LONGITUDE);

  Serial.print("Fordere Wetter an: ");
  Serial.println(url);

  http.begin(url);
  int httpCode = http.GET();

  if (httpCode == HTTP_CODE_OK) {
    String payload = http.getString();
    
    // Da das JSON groß ist, reservieren wir ausreichend Speicher im RAM (JsonDocument)
    JsonDocument doc;
    DeserializationError error = deserializeJson(doc, payload);

    if (!error) {
      // 1. Aktuelles Wetter parsen
      tempHeute = doc["current"]["temperature_2m"];
      int codeHeute = doc["current"]["weather_code"];
      wetterHeute = translateWmoCode(codeHeute);

      // 2. Vorhersage parsen (Index 1 ist Morgen, Index 2 ist Übermorgen, da Index 0 = Heute ist)
      for (int i = 0; i < 2; i++) {
        int fcastIdx = i + 1; 
        int codeFcast = doc["daily"]["weather_code"][fcastIdx];
        fcastZustand[i] = translateWmoCode(codeFcast);
        fcastMin[i] = doc["daily"]["temperature_2m_min"][fcastIdx];
        fcastMax[i] = doc["daily"]["temperature_2m_max"][fcastIdx];
      }

      Serial.println("Wetter erfolgreich aktualisiert!");
    } else {
      Serial.print("JSON Parsing Fehler: ");
      Serial.println(error.c_str());
    }
  } else {
    Serial.print("HTTP-Fehler: ");
    Serial.println(httpCode);
  }
  http.end();
}


/**
 * Berechnet die X-Startposition, um einen Text horizontal zu zentrieren.
 * @param text Der anzuzeigende String
 * @return Die berechnete X-Koordinate für matrix.setCursor()
 */
int getXForCenteredText(const char* text) {
  int16_t x1, y1;
  uint16_t breite, hoehe;
  matrix.getTextBounds(text, 0, 0, &x1, &y1, &breite, &hoehe);
  
  int xPosition = (MATRIX_BREITE - breite) / 2;
  if (xPosition < 0) xPosition = 0;
  return xPosition;
}

/**
 * Zeichnet ein einfaches Wettersymbol auf die rechte Seite des Displays (X=48 bis 64, Y=17 bis 32).
 * @param zustand Der Wetterzustand als Text
 */
void drawWeatherIcon(const char* zustand) {
  const int iconX = 48;
  const int iconY = 17;

  if (strcmp(zustand, "Sonnig") == 0) {
    // Ausgefüllter Sonnenkern
    matrix.fillCircle(iconX + 7, iconY + 7, 2, gelb);
    
    // Achsen-Strahlen (oben, unten, links, rechts) - leicht abgesetzt (Länge 2)
    matrix.drawFastVLine(iconX + 7, iconY + 1, 2, orange);
    matrix.drawFastVLine(iconX + 7, iconY + 11, 2, orange);
    matrix.drawFastHLine(iconX + 1, iconY + 7, 2, orange);
    matrix.drawFastHLine(iconX + 11, iconY + 7, 2, orange);
    
    // Diagonale Strahlen (schräge Pixel)
    matrix.drawPixel(iconX + 3, iconY + 3, orange);
    matrix.drawPixel(iconX + 11, iconY + 3, orange);
    matrix.drawPixel(iconX + 3, iconY + 11, orange);
    matrix.drawPixel(iconX + 11, iconY + 11, orange);
  } 
  else if (strcmp(zustand, "Regen") == 0) {
    matrix.fillCircle(iconX + 5, iconY + 6, 3, mittelblau);
    matrix.fillCircle(iconX + 10, iconY + 5, 4, mittelblau);
    matrix.fillCircle(iconX + 6, iconY + 8, 3, mittelblau);
    
    matrix.drawPixel(iconX + 4, iconY + 12, cyan);
    matrix.drawPixel(iconX + 8, iconY + 13, cyan);
    matrix.drawPixel(iconX + 12, iconY + 12, cyan);
  } 
  else { // Wolkig
    matrix.fillCircle(iconX + 5, iconY + 9, 3, dunkelgrau);
    matrix.fillCircle(iconX + 10, iconY + 8, 4, dunkelgrau);
    matrix.fillRoundRect(iconX + 2, iconY + 9, 12, 5, 2, dunkelgrau);
  }
}

void setup(void) {
  Serial.begin(9600);

  ProtomatterStatus status = matrix.begin();
  if(status != PROTOMATTER_OK) { for(;;); }

  matrix.fillScreen(0);
  matrix.show();

  Serial.print("Verbinde mit ");
  Serial.println(ssid);
  WiFi.begin(ssid, password);

  // Reaktivierte und optimierte WLAN-Animation unter Nutzung des Double-Buffers
  int waveStep = 0;
  while (WiFi.status() != WL_CONNECTED) {
    matrix.fillScreen(schwarz);
    matrix.setTextSize(1);
    
    // Text linksbündig in dezentem Grau
    matrix.setTextColor(mittelgrau, schwarz);
    matrix.setCursor(4, 12);
    matrix.print("WLAN...");

    // Starke Kontrastfarben für die Animation
    uint16_t aktiv = orange;
    uint16_t inaktiv = dunkelgrau;

    // Zentrum des WLAN-Symbols rechts unten
    uint8_t xpos = 62;
    uint8_t ypos = 30;
    matrix.drawPixel(xpos, ypos, aktiv);
    matrix.drawCircleHelper(xpos, ypos, 4, 1, (waveStep >= 1) ? aktiv : inaktiv);
    matrix.drawCircleHelper(xpos, ypos, 8, 1, (waveStep >= 2) ? aktiv : inaktiv);
    matrix.drawCircleHelper(xpos, ypos, 12, 1, (waveStep >= 3) ? aktiv : inaktiv);

    matrix.show(); // Synchroner Pufferwechsel verhindert Flackern
    
    delay(300);
    waveStep = (waveStep + 1) % 4;
  }
  Serial.println("\nWLAN verbunden!");

  configTime(gmtOffset_sec, daylightOffset_sec, ntpServer);

  // Das erste Mal Wetter direkt nach dem WLAN-Aufbau laden
  updateWeather();
  letzterWetterAbruf = millis();
}

void loop(void) {
  // --- Aktuelles Datum und Uhrzeit abrufen ---
  struct tm timeinfo;
  if(!getLocalTime(&timeinfo)){
    return;
  }

  // --- COOPERATIVE TIMING: WETTER-UPDATE ---
  if (millis() - letzterWetterAbruf >= WETTER_INTERVALL) {
    letzterWetterAbruf = millis();
    updateWeather(); // Holt zyklisch neue Daten, ohne die Uhr zu blockieren
  }

  // --- ANZEIGEMODUS ROTATION ---
  if (millis() - letzteAnzeigeUmschaltung >= ANZEIGE_INTERVALL) {
    letzteAnzeigeUmschaltung = millis();
    anzeigeModus = (anzeigeModus + 1) % 4; 
  }

  char timeString[9];
  char dateString[11];
  char dayString[12];
  strftime(timeString, sizeof(timeString), "%H:%M:%S", &timeinfo);
  strftime(dateString, sizeof(dateString), "%d.%m.%Y", &timeinfo);
  
  const char* wochentage[] = {"Sonntag", "Montag", "Dienstag", "Mittwoch", "Donnerstag", "Freitag", "Samstag"};
  const char* kuerzel[]    = {"So", "Mo", "Di", "Mi", "Do", "Fr", "Sa"};
  strcpy(dayString, wochentage[timeinfo.tm_wday]);

  matrix.fillScreen(schwarz);
  matrix.setTextSize(1);

  // Zeile 1: Uhrzeit IMMER OBEN
  matrix.setTextColor(hellgrau, schwarz);
  matrix.setCursor(getXForCenteredText(timeString), 2);
  matrix.print(timeString);

  const int wetterTextX = 2;
  const uint16_t textFarbe[] = {mittelblau, gruen, orange, violett}; 
  matrix.setTextColor(textFarbe[anzeigeModus], schwarz);

  if (anzeigeModus == 0) {
    // MODUS 0: Kalenderdaten
    matrix.setCursor(wetterTextX, 13);
    matrix.print(dayString);
    matrix.setTextColor(cyan, schwarz);
    matrix.setCursor(wetterTextX, 24);
    matrix.print(dateString);

  } else if (anzeigeModus == 1) {
    // MODUS 1: Wetter Heute
    matrix.setCursor(wetterTextX, 13);
    matrix.print(wetterHeute);

    char tempBuf[10];
    char valBuf[6];
    dtostrf(tempHeute, 2, 1, valBuf);
    snprintf(tempBuf, sizeof(tempBuf), "%s C", valBuf);
    
    matrix.setTextColor(cyan, schwarz);
    matrix.setCursor(wetterTextX, 24);
    matrix.print(tempBuf);

    drawWeatherIcon(wetterHeute.c_str());

  } else if (anzeigeModus >= 2) {
    // MODUS 2 & 3: Rollierende Vorschau (Morgen / Übermorgen)
    int tDelta = anzeigeModus - 1; 
    int fcastWdayIdx = (timeinfo.tm_wday + tDelta) % 7; 
    const char* aktuellerZustand = fcastZustand[tDelta - 1].c_str();
    
    char zBuf[12];
    snprintf(zBuf, sizeof(zBuf), "%s:%s", kuerzel[fcastWdayIdx], aktuellerZustand);
    matrix.setCursor(wetterTextX, 13);
    matrix.print(zBuf);

    char tBuf[12];
    snprintf(tBuf, sizeof(tBuf), "%d-%d C", fcastMin[tDelta - 1], fcastMax[tDelta - 1]);
    matrix.setTextColor(cyan, schwarz);
    matrix.setCursor(wetterTextX, 24);
    matrix.print(tBuf);

    drawWeatherIcon(aktuellerZustand);
  }

  matrix.show();
  delay(50);
}
