#pragma once

// Fault catalogue of openClu (sms-alerts-impl.md §Faults and severities, operator 2026-11-25): every fault code with
// its Polish ASCII text (at most 40 characters), default severity, source kind, whether the admin may select it for
// notifications (D10) and whether it is selected by default (D4: diagnostic counters off). The rows are grouped by
// the board feature they need (Need); join<Features, portal>() builds at compile time the catalogue of one image from
// the groups it needs, in catalogue order. One constant, no text twice. Pure constexpr data: any task.

#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string_view>

#include "board_types.h"
#include "notify_catalog.h"

namespace faults
{

using notify::CatalogEntry;
using notify::Severity;

// Board feature a group of codes needs (O0 catalogue "classes"); Portal = images with PLATFORM_STARTUP_PORTAL (D11).
enum class Need : uint8_t
{
  Always,
  Psram,
  Ethernet,
  Portal,
  Display,
  Touch,
  Assets,
  AssetsDisplay,
  DisplaySmartpanel,
  Rtc,
  OledService,
  Clu,
  Lua,
  Lite,
  AdcValue,
  I2cExpander,
  Mqtt,
  MqttTls,
  MqttChannels,
  Onewire,
  Rs485,
  Modbus,
  Tfbus,
  TfbusSmartpanel,
  CluRs485,
  GateAlarm,
};

namespace detail
{

// needed() for the screen, time and network needs.
constexpr bool needed_device(Need need, const board_model::Features &f, bool portal)
{
  switch (need)
  {
  case Need::Psram:
    return f.psram;
  case Need::Ethernet:
    return f.ethernet;
  case Need::Portal:
    return portal;
  case Need::Display:
    return f.display;
  case Need::Touch:
    return f.touch;
  case Need::Assets:
    return f.assets;
  case Need::AssetsDisplay:
    return f.assets && f.display;
  case Need::DisplaySmartpanel:
    return f.display && f.smartpanel;
  case Need::Rtc:
    return f.rtc;
  case Need::OledService:
    return f.oled_service;
  default:
    return need == Need::Always;
  }
}

// needed() for the CLU emulation and plugin needs.
constexpr bool needed_clu(Need need, const board_model::Features &f)
{
  switch (need)
  {
  case Need::Clu:
    return f.clu;
  case Need::Lua:
    return f.lua;
  case Need::Lite:
    return f.clu && !f.lua;
  case Need::AdcValue:
    return f.adc_value;
  case Need::I2cExpander:
    return f.i2c_expander;
  case Need::Mqtt:
    return f.mqtt;
  case Need::MqttTls:
    return f.mqtt && f.mqtt_tls;
  case Need::MqttChannels:
    return f.mqtt && f.clu; // the MQTT plugin; the broker session of the tfbus image has no channels (2026-11-25)
  default:
    return false;
  }
}

// needed() for the bus, TF-Bus and gate needs.
constexpr bool needed_bus(Need need, const board_model::Features &f)
{
  switch (need)
  {
  case Need::Onewire:
    return f.onewire;
  case Need::Rs485:
    return f.rs485;
  case Need::Modbus:
    return f.modbus;
  case Need::Tfbus:
    return f.tfbus_slave;
  case Need::TfbusSmartpanel:
    return f.tfbus_slave && f.smartpanel;
  case Need::CluRs485:
    return f.clu && f.rs485;
  case Need::GateAlarm:
    return f.gate_alarm;
  default:
    return false;
  }
}

} // namespace detail

// True when an image with features `f` (and the startupPortal registration when `portal`) has the codes of `need`.
constexpr bool needed(Need need, const board_model::Features &f, bool portal)
{
  if (need <= Need::OledService)
  {
    return detail::needed_device(need, f, portal);
  }
  return need <= Need::MqttChannels ? detail::needed_clu(need, f) : detail::needed_bus(need, f);
}

// One group: the rows of one area that need the same feature, consecutive in catalogue order.
struct Group
{
  Need need;
  const CatalogEntry *rows;
  std::size_t count;
};

// Area sys, need Always.
inline constexpr notify::CatalogEntry kSys0[] = {
  { "sys.safeMode", Severity::Error, "Tryb awaryjny po serii awarii", "subsystem", true, true },
  { "sys.rescueMode", Severity::Error, "Tryb ratunkowy, bez autorestartu", "subsystem", true, true },
  { "sys.settingsUnreadable", Severity::Warning, "Ustawienia nieczytelne, domyslne", "subsystem", true, true },
  { "sys.settingsErased", Severity::Critical, "Ustawienia skasowane przy starcie", "subsystem", true, true },
  { "sys.nvsLow", Severity::Warning, "Malo miejsca w pamieci ustawien", "subsystem", true, true },
  { "sys.settingsFieldsReset", Severity::Warning, "Czesc ustawien zastapiona domyslnymi", "subsystem", true, true },
  { "sys.crashRestart", Severity::Warning, "Ostatni restart byl awaria", "subsystem", true, true },
  { "sys.coredump", Severity::Warning, "Zapisany zrzut pamieci z awarii", "subsystem", true, true },
  { "sys.heapLow", Severity::Warning, "Malo wolnej pamieci RAM", "subsystem", true, true },
  { "sys.stackLow", Severity::Warning, "Malo wolnego stosu zadania", "device", true, true },
};
// Area sys, need Psram.
inline constexpr notify::CatalogEntry kSys1[] = {
  { "sys.psramLow", Severity::Warning, "Malo wolnej pamieci PSRAM", "subsystem", true, true },
};
// Area sys, need Always.
inline constexpr notify::CatalogEntry kSys2[] = {
  { "sys.webReplyNoMemory", Severity::Warning, "Odpowiedzi WWW odrzucone, brak RAM", "subsystem", true, false },
  { "sys.webRequestNoMemory", Severity::Warning, "Zapytania WWW odrzucone, brak RAM", "subsystem", true, false },
  { "sys.loginLocked", Severity::Warning, "Logowanie zablokowane po 5 bledach", "subsystem", true, false },
  { "sys.logRawIdf", Severity::Warning, "Komunikaty systemu bez formatowania", "subsystem", true, false },
  { "sys.noAdminPassword", Severity::Warning, "Brak hasla administratora", "subsystem", false, true },
  { "sys.settingsNoMemory", Severity::Error, "Brak pamieci na ustawienia", "subsystem", true, true },
  { "sys.listenerMissing", Severity::Warning, "Zmiana ustawien wymaga restartu", "subsystem", true, true },
  { "sys.webServerDown", Severity::Critical, "Serwer WWW nie wystartowal", "subsystem", true, true },
  { "sys.timeInvalid", Severity::Warning, "Brak waznego czasu (RTC ani NTP)", "subsystem", true, true },
};
// Area storage, need Always.
inline constexpr notify::CatalogEntry kStorage0[] = {
  { "storage.unmounted", Severity::Critical, "Pamiec plikow niedostepna", "subsystem", true, true },
};
// Area storage, need Clu.
inline constexpr notify::CatalogEntry kStorage1[] = {
  { "storage.formatted", Severity::Critical, "Pamiec plikow sformatowana przy starcie", "subsystem", true, true },
};
// Area storage, need Always.
inline constexpr notify::CatalogEntry kStorage2[] = {
  { "storage.fdExhausted", Severity::Error, "Brak wolnych deskryptorow plikow", "subsystem", true, false },
};
// Area net, need Always.
inline constexpr notify::CatalogEntry kNet0[] = {
  { "net.noSocket", Severity::Warning, "Brak wolnego gniazda sieciowego", "channel", true, false },
};
// Area net, need Ethernet.
inline constexpr notify::CatalogEntry kNet1[] = {
  { "net.ethNoPhy", Severity::Error, "Ethernet: brak ukladu PHY", "device", true, true },
  { "net.ethUnstable", Severity::Error, "Ethernet niestabilny, odlacz zasilanie", "device", true, true },
  { "net.ethNoLink", Severity::Error, "Ethernet: brak kabla", "device", true, true },
  { "net.ethNoIp", Severity::Warning, "Ethernet bez adresu IP (DHCP)", "device", true, true },
};
// Area net, need Always.
inline constexpr notify::CatalogEntry kNet2[] = {
  { "net.ipConfigError", Severity::Warning, "Blad konfiguracji adresu IP", "subsystem", true, true },
};
// Area portal, need Portal.
inline constexpr notify::CatalogEntry kPortal0[] = {
  { "portal.rejected", Severity::Warning, "Portal odrzucil rejestracje", "subsystem", true, true },
  { "portal.error", Severity::Warning, "Rejestracja w portalu nieudana", "subsystem", true, true },
  { "portal.badSlug", Severity::Warning, "Nazwa openClu niezgodna z portalem", "subsystem", true, true },
  { "portal.badAddress", Severity::Warning, "Adres openClu spoza sieci LAN", "subsystem", true, true },
};
// Area display, need Display.
inline constexpr notify::CatalogEntry kDisplay0[] = {
  { "display.dead", Severity::Critical, "Ekran nie dziala", "device", true, true },
};
// Area display, need Touch.
inline constexpr notify::CatalogEntry kDisplay1[] = {
  { "display.touchDead", Severity::Error, "Panel dotykowy nie odpowiada", "device", true, true },
};
// Area display, need Display.
inline constexpr notify::CatalogEntry kDisplay2[] = {
  { "display.uiDead", Severity::Error, "Interfejs ekranu nie dziala", "device", true, true },
  { "display.uiMemoryLow", Severity::Warning, "Brak pamieci na widok ekranu", "device", true, true },
  { "display.switchLate", Severity::Warning, "Ekran: spoznione klatki", "device", true, false },
};
// Area display, need Assets.
inline constexpr notify::CatalogEntry kDisplay3[] = {
  { "display.assetsMissing", Severity::Warning, "Brak czcionek i skorek SmartPanela", "subsystem", true, true },
};
// Area display, need AssetsDisplay.
inline constexpr notify::CatalogEntry kDisplay4[] = {
  { "display.skinBgFailed", Severity::Warning, "Tlo skorki SmartPanela nie wczytane", "device", true, true },
};
// Area display, need DisplaySmartpanel.
inline constexpr notify::CatalogEntry kDisplay5[] = {
  { "display.spNoMemory", Severity::Error, "Ekran SmartPanela bez pamieci", "device", true, true },
};
// Area board, need Always.
inline constexpr notify::CatalogEntry kBoard0[] = {
  { "board.imageMismatch", Severity::Error, "Obraz nie pasuje do plytki", "device", true, true },
  { "board.flashLarger", Severity::Warning, "Flash wieksza niz obraz", "device", true, true },
  { "board.limitNearFull", Severity::Warning, "Pojemnosc plytki prawie wyczerpana", "device", true, true },
  { "board.i2cDead", Severity::Error, "Magistrala I2C plytki nie dziala", "device", true, true },
  { "board.expanderDead", Severity::Error, "Ekspander CH422G nie odpowiada", "device", true, true },
};
// Area board, need Rtc.
inline constexpr notify::CatalogEntry kBoard1[] = {
  { "board.rtcDead", Severity::Error, "Zegar RTC plytki nie odpowiada", "device", true, true },
  { "board.rtcInvalid", Severity::Warning, "Zegar RTC bez waznego czasu", "device", true, true },
};
// Area board, need OledService.
inline constexpr notify::CatalogEntry kBoard2[] = {
  { "board.oledDead", Severity::Error, "Wyswietlacz OLED nie odpowiada", "device", true, true },
  { "board.oledNoMemory", Severity::Error, "Ekran OLED wylaczony, brak pamieci", "device", true, true },
};
// Area clu, need Clu.
inline constexpr notify::CatalogEntry kClu0[] = {
  { "clu.notRunning", Severity::Critical, "Emulacja CLU nie dziala", "subsystem", true, true },
  { "clu.noMemory", Severity::Error, "Brak pamieci emulacji CLU", "subsystem", true, true },
  { "clu.noFactory", Severity::Error, "Brak stalych fabrycznych CLU", "subsystem", true, true },
  { "clu.noSecretKey", Severity::Warning, "Brak Secret Key", "subsystem", true, true },
  { "clu.keyDerived", Severity::Warning, "Secret Key ustawiony awaryjnie", "subsystem", true, true },
  { "clu.noProjectKey", Severity::Warning, "Brak klucza projektu z OM", "subsystem", true, true },
  { "clu.keyStoreFailed", Severity::Error, "Klucz projektu niezapisany", "subsystem", true, true },
  { "clu.noModules", Severity::Error, "Brak modulow w openClu", "subsystem", true, true },
  { "clu.devicesRejected", Severity::Error, "Lista modulow odrzucona", "subsystem", true, true },
  { "clu.devicesReadError", Severity::Error, "Lista modulow nieodczytana", "subsystem", true, true },
  { "clu.sensorsDropped", Severity::Warning, "Usunieto czujniki 1-Wire bez huba", "subsystem", true, true },
  { "clu.bindingsDropped", Severity::Warning, "Odpieto zrodla od modulu wbudowanego", "subsystem", true, true },
  { "clu.outputsStale", Severity::Warning, "Wyjscia modulow nieodswiezone", "subsystem", true, true },
  { "clu.objectNoMemory", Severity::Warning, "Brak pamieci na stan obiektow", "subsystem", true, true },
  { "clu.objectLimit", Severity::Error, "Za duzo obiektow dla tej plytki", "subsystem", true, true },
  { "clu.notListening", Severity::Error, "CLU nie nasluchuje (UDP/TFTP)", "channel", true, true },
  { "clu.tcpClosed", Severity::Error, "Kanal TCP 2001 zamkniety", "channel", true, true },
  { "clu.noProject", Severity::Critical, "Zaden projekt CLU nie dziala", "subsystem", true, true },
  { "clu.emergency", Severity::Critical, "CLU w trybie awaryjnym", "subsystem", true, true },
  { "clu.projectReadError", Severity::Error, "Nie odczytano plikow projektu", "subsystem", true, true },
  { "clu.stubObjects", Severity::Warning, "Obiekty bez wtyczki openClu", "subsystem", true, true },
  { "clu.modulesMissing", Severity::Warning, "Moduly spoza listy urzadzen", "subsystem", true, true },
};
// Area clu, need Lite.
inline constexpr notify::CatalogEntry kClu1[] = {
  { "clu.liteLoadFailed", Severity::Error, "Projekt LITE nie wystartowal", "subsystem", true, true },
  { "clu.liteLinesSkipped", Severity::Warning, "Linie projektu niewykonane", "subsystem", true, false },
  { "clu.liteTextCut", Severity::Warning, "Przyciety tekst w projekcie", "subsystem", true, false },
  { "clu.liteActionErrors", Severity::Warning, "Bledy akcji zdarzen projektu", "subsystem", true, false },
};
// Area clu, need Clu.
inline constexpr notify::CatalogEntry kClu2[] = {
  { "clu.eventsDropped", Severity::Warning, "Odrzucone zdarzenia CLU", "subsystem", true, false },
  { "clu.eventLoop", Severity::Warning, "Zdarzenia projektu w petli", "subsystem", true, false },
};
// Area clu, need Lua.
inline constexpr notify::CatalogEntry kClu3[] = {
  { "clu.eventNoMemory", Severity::Warning, "Zdarzenie bez pamieci Lua", "subsystem", true, false },
  { "clu.scriptTimeout", Severity::Warning, "Przekroczony czas skryptu", "subsystem", true, false },
  { "clu.luaHostError", Severity::Warning, "Blad Lua poza skryptem", "subsystem", true, false },
  { "clu.luaError", Severity::Warning, "Blad skryptu Lua", "subsystem", true, false },
  { "clu.luaNoMemory", Severity::Error, "Brak pamieci Lua", "subsystem", true, false },
  { "clu.luaNoPsram", Severity::Error, "Brak PSRAM dla Lua", "subsystem", true, false },
};
// Area clu, need Clu.
inline constexpr notify::CatalogEntry kClu4[] = {
  { "clu.treeNames", Severity::Warning, "Niepelne nazwy z drzewa projektu", "subsystem", true, true },
  { "clu.telnetDropped", Severity::Warning, "Dziennik telnet gubil wpisy", "channel", true, false },
  { "clu.fileNoMemory", Severity::Error, "Brak pamieci na plik CLU", "subsystem", true, false },
  { "clu.frameNoMemory", Severity::Error, "Brak pamieci na ramke CLU", "subsystem", true, false },
  { "clu.callRejected", Severity::Warning, "Odrzucone wywolanie CLU", "subsystem", true, true },
  { "clu.poolFull", Severity::Warning, "Pelna pula obiektow", "subsystem", true, false },
  { "clu.freedrawOverflow", Severity::Warning, "Przepelnienie bufora FreeDraw", "subsystem", true, false },
  { "clu.clientReportDropped", Severity::Warning, "Niewyslany raport klienta", "subsystem", true, false },
  { "clu.thermNoScheduler", Severity::Warning, "Termostat bez harmonogramu", "subsystem", true, true },
  { "clu.storageLoadFailed", Severity::Error, "Nie wczytano Storage", "subsystem", true, true },
  { "clu.storageSaveFailed", Severity::Error, "Nie zapisano Storage", "subsystem", true, true },
  { "clu.objectSettingsFailed", Severity::Error, "Problem z ustawieniami obiektow", "subsystem", true, true },
  { "clu.framesRejected", Severity::Warning, "Odrzucone ramki CLU", "subsystem", true, false },
  { "clu.repliesLost", Severity::Warning, "Utracone odpowiedzi na zapytania", "subsystem", true, false },
  { "clu.spTouchLost", Severity::Warning, "SmartPanel: utracone dotkniecia", "device", true, false },
  { "clu.spKeyNoScript", Severity::Warning, "SmartPanel: przyciski bez skryptu", "device", true, false },
  { "clu.spKeyErrors", Severity::Warning, "SmartPanel: bledy obslugi przyciskow", "device", true, false },
  { "clu.spRemoteFailed", Severity::Warning, "SmartPanel: nieudane wywolania CLU", "device", true, false },
  { "clu.spThermIdsRefused", Severity::Warning, "SmartPanel: odrzucone id termostatow", "device", true, false },
  { "clu.spThermQueueFull", Severity::Warning, "SmartPanel: pelna kolejka zapytan", "device", true, false },
  { "clu.valuePortsNoData", Severity::Warning, "Brak danych na portach pomiarowych", "subsystem", true, true },
  { "clu.remoteTooLong", Severity::Warning, "Za dlugie wywolanie innego CLU", "subsystem", true, false },
  { "clu.tcpDropped", Severity::Warning, "Odrzucone ramki TCP 2001", "channel", true, false },
  { "clu.udpSendFailed", Severity::Warning, "Nie wyslano ramek UDP", "channel", true, false },
  { "clu.ipMismatch", Severity::Warning, "Adres rozny od om.lua", "subsystem", true, true },
  { "clu.omIpRejected", Severity::Warning, "Odrzucony adres z Object Managera", "subsystem", true, true },
  { "clu.omIpInvalid", Severity::Warning, "Bledny adres z Object Managera", "subsystem", true, true },
  { "clu.omIpSaveFailed", Severity::Warning, "Blad zapisu adresu z OM", "subsystem", true, true },
  { "clu.omIpUnassigned", Severity::Warning, "Nieprzypisany adres z OM", "subsystem", true, true },
  { "clu.ipWaitTimeout", Severity::Warning, "Limit czasu oczekiwania na adres", "subsystem", true, true },
  { "clu.ipNoLink", Severity::Warning, "Brak polaczenia po nadaniu adresu", "subsystem", true, true },
  { "clu.portInputOverflow", Severity::Warning, "Kolejka wejsc portow przepelniona", "subsystem", true, false },
  { "clu.portUpdatesLost", Severity::Warning, "Utracone zmiany wyjsc modulow", "subsystem", true, false },
  { "clu.portQueueNoMemory", Severity::Error, "Brak wartosci ze zrodel danych", "subsystem", true, true },
  { "clu.shellClosed", Severity::Warning, "Konsola telnet 24 zamknieta", "channel", true, true },
  { "clu.spThermNoMemory", Severity::Warning, "SmartPanel: termostat bez pamieci", "device", true, true },
};
// Area plugin, need Clu.
inline constexpr notify::CatalogEntry kPlugin0[] = {
  { "plugin.esp32Config", Severity::Error, "Wtyczka ESP32 nie wystartowala", "subsystem", true, true },
  { "plugin.fileRejected", Severity::Warning, "Plik wtyczki odrzucony", "device", true, true },
  { "plugin.boardDefaults", Severity::Warning, "Funkcje plytki w trybie domyslnym", "subsystem", true, true },
  { "plugin.channelUnavailable", Severity::Warning, "Kanal wtyczki niedostepny", "subsystem", true, true },
};
// Area plugin, need AdcValue.
inline constexpr notify::CatalogEntry kPlugin1[] = {
  { "plugin.adcCalFailed", Severity::Warning, "Kalibracja ADC nieudana", "subsystem", true, true },
};
// Area plugin, need Clu.
inline constexpr notify::CatalogEntry kPlugin2[] = {
  { "plugin.bindingInvalid", Severity::Warning, "Bledne podpiecie portu", "channel", true, true },
};
// Area plugin, need AdcValue.
inline constexpr notify::CatalogEntry kPlugin3[] = {
  { "plugin.rangeMismatch", Severity::Warning, "Zakres wejscia analogowego niezgodny", "channel", true, true },
};
// Area plugin, need Clu.
inline constexpr notify::CatalogEntry kPlugin4[] = {
  { "plugin.samplerLate", Severity::Warning, "Pominiete probki wejsc pinow", "subsystem", true, false },
  { "plugin.pinConflict", Severity::Error, "Konflikt pinu GPIO", "device", true, true },
};
// Area plugin, need I2cExpander.
inline constexpr notify::CatalogEntry kPlugin5[] = {
  { "plugin.expanderNoMemory", Severity::Error, "Ekspandery bez pamieci", "subsystem", true, true },
  { "plugin.expanderNoAck", Severity::Error, "Ekspander nie odpowiada", "device", true, true },
  { "plugin.expanderOff", Severity::Warning, "Ekspander nie dziala", "device", true, true },
  { "plugin.i2cBusFailed", Severity::Warning, "Magistrala I2C nie wystartowala", "device", true, true },
};
// Area plugin, need Clu.
inline constexpr notify::CatalogEntry kPlugin6[] = {
  { "plugin.esp32NoMemory", Severity::Error, "Wtyczka ESP32 bez pamieci", "subsystem", true, true },
  { "plugin.configCopyNoMemory", Severity::Warning, "Brak pamieci na kopie konfiguracji", "device", true, true },
  { "plugin.taskFailed", Severity::Error, "Zadanie wtyczek nie wystartowalo", "device", true, true },
};
// Area mqtt, need Mqtt.
inline constexpr notify::CatalogEntry kMqtt0[] = {
  { "mqtt.settingsInvalid", Severity::Error, "MQTT: bledne ustawienia brokera", "subsystem", true, true },
  { "mqtt.noBroker", Severity::Error, "Brak polaczenia z brokerem MQTT", "subsystem", true, true },
  { "mqtt.flapping", Severity::Warning, "Broker MQTT rozlacza openClu", "subsystem", true, true },
};
// Area mqtt, need MqttChannels.
inline constexpr notify::CatalogEntry kMqtt3[] = {
  { "mqtt.mirrorNoMemory", Severity::Error, "Lustro MQTT nie dziala, brak RAM", "subsystem", true, true },
};
// Area mqtt, need MqttTls.
inline constexpr notify::CatalogEntry kMqtt1[] = {
  { "mqtt.tlsInsecure", Severity::Warning, "MQTT: certyfikat nie sprawdzany", "subsystem", true, true },
};
// Area mqtt, need MqttChannels.
inline constexpr notify::CatalogEntry kMqtt2[] = {
  { "mqtt.channelsConfig", Severity::Warning, "Kanaly MQTT nie dzialaja", "subsystem", true, true },
  { "mqtt.channelsNoData", Severity::Warning, "Kanaly MQTT bez danych", "subsystem", true, true },
  { "mqtt.fieldMissing", Severity::Warning, "Kanal MQTT: brak pola JSON", "channel", true, true },
  { "mqtt.decodeErrors", Severity::Warning, "Odrzucone wiadomosci MQTT", "subsystem", true, true },
  { "mqtt.messagesLost", Severity::Warning, "MQTT gubi wiadomosci", "subsystem", true, true },
  { "mqtt.bindingInvalid", Severity::Warning, "Bledne podpiecia kanalow MQTT", "subsystem", true, true },
  { "mqtt.pluginNoMemory", Severity::Error, "MQTT wylaczone, brak pamieci", "subsystem", true, true },
};
// Area onewire, need Onewire.
inline constexpr notify::CatalogEntry kOnewire0[] = {
  { "onewire.busDead", Severity::Error, "Magistrala 1-Wire nie dziala", "device", true, true },
  { "onewire.config", Severity::Warning, "Wtyczka 1-Wire nie dziala", "subsystem", true, true },
  { "onewire.sensorLost", Severity::Warning, "Zgubione czujniki 1-Wire", "device", true, true },
  { "onewire.calFailed", Severity::Warning, "Korekta termometrow 1-Wire nie dziala", "subsystem", true, true },
  { "onewire.crcErrors", Severity::Warning, "1-Wire: bledy CRC", "device", true, false },
  { "onewire.tooMany", Severity::Warning, "1-Wire: za duzo urzadzen", "device", true, true },
  { "onewire.duplicateRom", Severity::Warning, "1-Wire: czujnik na dwoch magistralach", "device", true, true },
  { "onewire.bindingInvalid", Severity::Warning, "Bledne podpiecia czujnikow 1-Wire", "subsystem", true, true },
  { "onewire.pluginNoMemory", Severity::Error, "1-Wire wylaczone, brak pamieci", "subsystem", true, true },
};
// Area rs485, need Rs485.
inline constexpr notify::CatalogEntry kRs4850[] = {
  { "rs485.busDead", Severity::Error, "Magistrala RS485 nie dziala", "device", true, true },
  { "rs485.slaveMapFailed", Severity::Error, "RS485: mapa slave niezapisana", "device", true, true },
  { "rs485.noReply", Severity::Warning, "RS485: brak odpowiedzi urzadzenia", "device", true, true },
  { "rs485.txErrors", Severity::Warning, "RS485: bledy transmisji", "device", true, true },
};
// Area modbus, need Modbus.
inline constexpr notify::CatalogEntry kModbus0[] = {
  { "modbus.config", Severity::Warning, "Kanaly Modbus nie dzialaja", "subsystem", true, true },
  { "modbus.noMemory", Severity::Error, "Modbus: brak pamieci na kanaly", "subsystem", true, true },
  { "modbus.noData", Severity::Warning, "Modbus: kanaly bez odpowiedzi", "subsystem", true, true },
  { "modbus.channelErrors", Severity::Warning, "Bledy kanalow Modbus", "subsystem", true, true },
  { "modbus.bindingInvalid", Severity::Warning, "Bledne podpiecia kanalow Modbus", "subsystem", true, true },
};
// Area tfbus, need Tfbus.
inline constexpr notify::CatalogEntry kTfbus0[] = {
  { "tfbus.notStarted", Severity::Error, "Modul TF-Bus nie wystartowal", "device", true, true },
  { "tfbus.uartFailed", Severity::Error, "UART TF-Bus nie wystartowal", "device", true, true },
  { "tfbus.guardTripped", Severity::Error, "TF-Bus: zabezpieczenie nadawania", "device", true, true },
  { "tfbus.noMemory", Severity::Error, "TF-Bus: brak pamieci na model", "device", true, true },
  { "tfbus.noClu", Severity::Warning, "TF-Bus: CLU nie odpytuje modulu", "device", true, true },
  { "tfbus.addressLost", Severity::Warning, "TF-Bus: modul stracil adres", "device", true, false },
  { "tfbus.xorRising", Severity::Warning, "TF-Bus: przybywa bledow XOR", "device", true, true },
  { "tfbus.latencyHigh", Severity::Warning, "TF-Bus: zbyt wolna odpowiedz", "device", true, true },
  { "tfbus.repliesLate", Severity::Warning, "TF-Bus: odpowiedzi za pozno", "device", true, true },
  { "tfbus.staleRequests", Severity::Warning, "TF-Bus: przeterminowane zapytania", "device", true, true },
  { "tfbus.lineErrors", Severity::Warning, "TF-Bus: bledy linii", "device", true, true },
  { "tfbus.fifoOverflows", Severity::Warning, "TF-Bus: przepelnienie odbioru", "device", true, true },
};
// Area tfbus, need TfbusSmartpanel.
inline constexpr notify::CatalogEntry kTfbus1[] = {
  { "tfbus.configMissing", Severity::Warning, "SmartPanel bez konfiguracji z CLU", "device", true, true },
  { "tfbus.copyWriteFailed", Severity::Warning, "Kopia konfiguracji niezapisana", "device", true, true },
  { "tfbus.inputDropped", Severity::Warning, "SmartPanel zgubil dotkniecie", "device", true, false },
  { "tfbus.screenNoSnapshot", Severity::Error, "Ekran SmartPanela bez obrazu", "device", true, true },
};
// Area tfbus, need Tfbus.
inline constexpr notify::CatalogEntry kTfbus2[] = {
  { "tfbus.uartErrors", Severity::Warning, "TF-Bus: bledy UART", "device", true, true },
  { "tfbus.statusNoMemory", Severity::Warning, "TF-Bus: stan modulu niedostepny", "device", true, true },
};
// Area gate, need CluRs485.
inline constexpr notify::CatalogEntry kGate0[] = {
  { "gate.modbusNoRs485", Severity::Error, "Bramka Modbus bez magistrali RS485", "device", true, true },
};
// Area gate, need Clu.
inline constexpr notify::CatalogEntry kGate1[] = {
  { "gate.modbusServerNoMemory", Severity::Error, "ModbusServer bez pamieci na mape", "subsystem", true, true },
  { "gate.floatEmergency", Severity::Warning, "Bramka awaryjna: zly typ float", "subsystem", true, true },
};
// Area gate, need GateAlarm.
inline constexpr notify::CatalogEntry kGate2[] = {
  { "gate.alarmNotRunning", Severity::Critical, "Bramka alarmowa nie dziala", "subsystem", true, true },
  { "gate.alarmMqttOff", Severity::Error, "Bramka alarmowa: MQTT wylaczone", "subsystem", true, true },
  { "gate.alarmNoPrefix", Severity::Error, "Bramka alarmowa: brak prefiksow", "subsystem", true, true },
  { "gate.alarmNoBroker", Severity::Critical, "Bramka alarmowa: brak brokera", "subsystem", true, true },
  { "gate.alarmPanelSilent", Severity::Critical, "Bramka alarmowa: centrala milczy", "subsystem", true, true },
  { "gate.alarmOtherHub", Severity::Error, "Bramka alarmowa: inna centrala", "subsystem", true, true },
  { "gate.alarmMapDamaged", Severity::Error, "Tabela bramki byla uszkodzona", "subsystem", true, true },
  { "gate.alarmMapSaveFailed", Severity::Error, "Tabela bramki nie zapisuje sie", "subsystem", true, true },
  { "gate.alarmUnknownValues", Severity::Warning, "Nieznane wartosci z centrali", "subsystem", true, false },
  { "gate.alarmCmdRefused", Severity::Warning, "Odrzucone polecenia alarmu", "subsystem", true, false },
  { "gate.alarmCmdDropped", Severity::Warning, "Polecenia porzucone przy State 0", "subsystem", true, false },
  { "gate.alarmCmdUnconfirmed", Severity::Warning, "Polecenia alarmu niepotwierdzone", "subsystem", true, false },
  { "gate.alarmMsgOversize", Severity::Warning, "Za dlugie wiadomosci MQTT alarmu", "subsystem", true, false },
  { "gate.alarmMapFull", Severity::Warning, "Pelna tabela bramki", "subsystem", true, false },
  { "gate.alarmJablotron", Severity::Warning, "Obiekty Jablotron nie dzialaja", "subsystem", true, true },
};

// Every group in catalogue order (O0 order of the areas and rows).
inline constexpr Group kGroups[] = {
  { Need::Always, kSys0, std::size(kSys0) },
  { Need::Psram, kSys1, std::size(kSys1) },
  { Need::Always, kSys2, std::size(kSys2) },
  { Need::Always, kStorage0, std::size(kStorage0) },
  { Need::Clu, kStorage1, std::size(kStorage1) },
  { Need::Always, kStorage2, std::size(kStorage2) },
  { Need::Always, kNet0, std::size(kNet0) },
  { Need::Ethernet, kNet1, std::size(kNet1) },
  { Need::Always, kNet2, std::size(kNet2) },
  { Need::Portal, kPortal0, std::size(kPortal0) },
  { Need::Display, kDisplay0, std::size(kDisplay0) },
  { Need::Touch, kDisplay1, std::size(kDisplay1) },
  { Need::Display, kDisplay2, std::size(kDisplay2) },
  { Need::Assets, kDisplay3, std::size(kDisplay3) },
  { Need::AssetsDisplay, kDisplay4, std::size(kDisplay4) },
  { Need::DisplaySmartpanel, kDisplay5, std::size(kDisplay5) },
  { Need::Always, kBoard0, std::size(kBoard0) },
  { Need::Rtc, kBoard1, std::size(kBoard1) },
  { Need::OledService, kBoard2, std::size(kBoard2) },
  { Need::Clu, kClu0, std::size(kClu0) },
  { Need::Lite, kClu1, std::size(kClu1) },
  { Need::Clu, kClu2, std::size(kClu2) },
  { Need::Lua, kClu3, std::size(kClu3) },
  { Need::Clu, kClu4, std::size(kClu4) },
  { Need::Clu, kPlugin0, std::size(kPlugin0) },
  { Need::AdcValue, kPlugin1, std::size(kPlugin1) },
  { Need::Clu, kPlugin2, std::size(kPlugin2) },
  { Need::AdcValue, kPlugin3, std::size(kPlugin3) },
  { Need::Clu, kPlugin4, std::size(kPlugin4) },
  { Need::I2cExpander, kPlugin5, std::size(kPlugin5) },
  { Need::Clu, kPlugin6, std::size(kPlugin6) },
  { Need::Mqtt, kMqtt0, std::size(kMqtt0) },
  { Need::MqttChannels, kMqtt3, std::size(kMqtt3) },
  { Need::MqttTls, kMqtt1, std::size(kMqtt1) },
  { Need::MqttChannels, kMqtt2, std::size(kMqtt2) },
  { Need::Onewire, kOnewire0, std::size(kOnewire0) },
  { Need::Rs485, kRs4850, std::size(kRs4850) },
  { Need::Modbus, kModbus0, std::size(kModbus0) },
  { Need::Tfbus, kTfbus0, std::size(kTfbus0) },
  { Need::TfbusSmartpanel, kTfbus1, std::size(kTfbus1) },
  { Need::Tfbus, kTfbus2, std::size(kTfbus2) },
  { Need::CluRs485, kGate0, std::size(kGate0) },
  { Need::Clu, kGate1, std::size(kGate1) },
  { Need::GateAlarm, kGate2, std::size(kGate2) },
};

// Number of codes of every group (the full catalogue).
consteval std::size_t full_count()
{
  std::size_t n = 0;
  for (const Group &g : kGroups)
  {
    n += g.count;
  }
  return n;
}

// Codes in the full catalogue (every image feature on).
inline constexpr std::size_t kFullCount = full_count();
static_assert(kFullCount <= 255, "a code index is a uint8_t");

// Marker of "no index": a code absent from a catalogue.
inline constexpr uint8_t kNoIndex = 0xFF;

// The full catalogue: every group in order.
consteval std::array<CatalogEntry, kFullCount> join_full()
{
  std::array<CatalogEntry, kFullCount> out{};
  std::size_t n = 0;
  for (const Group &g : kGroups)
  {
    for (std::size_t i = 0; i < g.count; ++i)
    {
      out[n++] = g.rows[i];
    }
  }
  return out;
}

inline constexpr std::array<CatalogEntry, kFullCount> kFull = join_full();

// Need of the code at full index `index` (Always for an index out of range).
constexpr Need need_of(std::size_t index)
{
  for (const Group &g : kGroups)
  {
    if (index < g.count)
    {
      return g.need;
    }
    index -= g.count;
  }
  return Need::Always;
}

// Index of `code` in kFull, kNoIndex when absent.
constexpr uint8_t find_index(std::string_view code)
{
  for (std::size_t i = 0; i < kFull.size(); ++i)
  {
    if (code == kFull[i].code)
    {
      return static_cast<uint8_t>(i);
    }
  }
  return kNoIndex;
}

namespace detail
{
// Not constexpr: reached only for a code missing from the catalogue, which makes code() fail to compile.
uint8_t unknown_code();
} // namespace detail

// Index of `code` in kFull, checked at compile time (a typo does not compile).
consteval uint8_t code(std::string_view name)
{
  const uint8_t i = find_index(name);
  return i == kNoIndex ? detail::unknown_code() : i;
}

// Codes the image with features `F` (and the portal registration when `Portal`) has.
template <const board_model::Features &F, bool Portal> consteval std::size_t board_count()
{
  std::size_t n = 0;
  for (const Group &g : kGroups)
  {
    n += needed(g.need, F, Portal) ? g.count : 0;
  }
  return n;
}

// The catalogue of one image: the groups it needs, in catalogue order.
template <const board_model::Features &F, bool Portal> consteval auto join()
{
  std::array<CatalogEntry, board_count<F, Portal>()> out{};
  std::size_t n = 0;
  for (const Group &g : kGroups)
  {
    for (std::size_t i = 0; needed(g.need, F, Portal) && i < g.count; ++i)
    {
      out[n++] = g.rows[i];
    }
  }
  return out;
}

namespace detail
{

// True when `c` is <area>.<name>: a lower-case area of letters and digits, one dot, a name of letters and digits.
constexpr bool code_ok(std::string_view c)
{
  const std::size_t dot = c.find('.');
  if (dot == 0 || dot == std::string_view::npos || dot + 1 == c.size())
  {
    return false;
  }
  for (std::size_t k = 0; k < c.size(); ++k)
  {
    const char ch = c[k];
    const bool alnum = (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || (k > dot && ch >= 'A' && ch <= 'Z');
    if (k != dot && !alnum)
    {
      return false;
    }
  }
  return true;
}

// True when `t` is printable ASCII of 1..40 characters (the rule's GSM 7-bit limit).
constexpr bool text_ok(std::string_view t)
{
  if (t.empty() || t.size() > 40)
  {
    return false;
  }
  for (const char ch : t)
  {
    if (ch < 0x20 || ch > 0x7E)
    {
      return false;
    }
  }
  return true;
}

} // namespace detail

// True when every code of `rows` passes code_ok(), is unique, and its text passes text_ok().
constexpr bool valid(const CatalogEntry *rows, std::size_t count)
{
  for (std::size_t i = 0; i < count; ++i)
  {
    if (!detail::code_ok(rows[i].code) || !detail::text_ok(rows[i].text))
    {
      return false;
    }
    for (std::size_t j = 0; j < i; ++j)
    {
      if (std::string_view(rows[i].code) == rows[j].code)
      {
        return false;
      }
    }
  }
  return true;
}

static_assert(valid(kFull.data(), kFull.size()), "fault catalogue: code format, unique code or text rule broken");

// JSON name of a need (catalogue table of the docs): "always", "psram", ...
const char *need_name(Need need);

} // namespace faults
