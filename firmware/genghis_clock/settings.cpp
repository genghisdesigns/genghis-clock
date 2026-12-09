#include "settings.h"
#include "config.h"
#include <Preferences.h>
#include <time.h>

const TzPreset TZ_PRESETS[] = {
  {"Paris", "CET-1CEST,M3.5.0,M10.5.0/3"},
  {"Tokyo", "JST-9"},
  {"Delhi", "IST-5:30"},
  {"Londres", "GMT0BST,M3.5.0/1,M10.5.0"},
  {"New York", "EST5EDT,M3.2.0,M11.1.0"},
};
const size_t TZ_PRESET_COUNT = sizeof(TZ_PRESETS) / sizeof(TZ_PRESETS[0]);

Settings g_settings;
static Preferences prefs;

void settingsLoad() {
  prefs.begin("genghis", true);
  g_settings.tzName = prefs.getString("tzName", TZ_PRESETS[0].name);
  g_settings.tz = prefs.getString("tz", TZ_PRESETS[0].posix);
  g_settings.city = prefs.getString("city", DEFAULT_CITY);
  g_settings.lat = prefs.getFloat("lat", DEFAULT_LAT);
  g_settings.lon = prefs.getFloat("lon", DEFAULT_LON);
  g_settings.updateUrl = prefs.getString("url", UPDATE_URL);
  g_settings.brightness = prefs.getUChar("bright", 180);
  g_settings.sleepS = prefs.getUShort("sleep", 60);
  g_settings.password = prefs.getString("pass", GENGHIS_PASSWORD);
  g_settings.haUrl = prefs.getString("haUrl", "");
  g_settings.haToken = prefs.getString("haTok", "");
  prefs.end();
  if (g_settings.brightness < 10) g_settings.brightness = 10;
}

void settingsSave() {
  prefs.begin("genghis", false);
  prefs.putString("tzName", g_settings.tzName);
  prefs.putString("tz", g_settings.tz);
  prefs.putString("city", g_settings.city);
  prefs.putFloat("lat", g_settings.lat);
  prefs.putFloat("lon", g_settings.lon);
  prefs.putString("url", g_settings.updateUrl);
  prefs.putUChar("bright", g_settings.brightness);
  prefs.putUShort("sleep", g_settings.sleepS);
  prefs.putString("pass", g_settings.password);
  prefs.putString("haUrl", g_settings.haUrl);
  prefs.putString("haTok", g_settings.haToken);
  prefs.end();
}

void settingsApplyTz() {
  setenv("TZ", g_settings.tz.c_str(), 1);
  tzset();
}

void settingsNextTzPreset() {
  size_t next = 0;
  for (size_t i = 0; i < TZ_PRESET_COUNT; i++) {
    if (g_settings.tz == TZ_PRESETS[i].posix) {
      next = (i + 1) % TZ_PRESET_COUNT;
      break;
    }
  }
  g_settings.tzName = TZ_PRESETS[next].name;
  g_settings.tz = TZ_PRESETS[next].posix;
  settingsSave();
  settingsApplyTz();
}
