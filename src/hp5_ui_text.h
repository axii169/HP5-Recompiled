#pragma once
#include <string_view>

namespace hp5::text {
// Set once while mounting title data. Pending menu changes apply on restart.
inline int active = -1;
inline int Index(std::string_view code) {
  return code == "de" ? 0 : code == "fr" ? 1 : code == "es" ? 2 : code == "it" ? 3 : -1;
}

inline std::u16string_view Label(std::u16string_view key) {
  if (active < 0) return key;
  struct Row { std::u16string_view en, localized[4]; };
  static constexpr Row rows[]{
    {u"Default", {u"Standard", u"Par défaut", u"Predeterminado", u"Predefinito"}},
    {u"Fullscreen", {u"Vollbild", u"Plein écran", u"Pantalla completa", u"Schermo intero"}},
    {u"Off", {u"Aus", u"Non", u"No", u"No"}},
    {u"On", {u"Ein", u"Oui", u"Sí", u"Sì"}},
    {u"Window resolution", {u"Fensterauflösung", u"Résolution fenêtre", u"Resolución de ventana", u"Risoluzione finestra"}},
    {u"Render resolution", {u"Renderauflösung", u"Résolution de rendu", u"Resolución de render", u"Risoluzione rendering"}},
    {u"Antialiasing", {u"Kantenglättung", u"Anticrénelage", u"Suavizado", u"Antialiasing"}},
    {u"Bloom", {u"Leuchten", u"Halo lumineux", u"Resplandor", u"Bagliore"}},
    {u"Depth of field", {u"Tiefenschärfe", u"Profondeur de champ", u"Profundidad de campo", u"Profondità di campo"}},
    {u"Color grading", {u"Filmfarben", u"Couleurs du film", u"Colores de película", u"Colori del film"}},
    {u"FPS limit", {u"FPS-Limit", u"Limite d'IPS", u"Límite de FPS", u"Limite FPS"}},
    {u"Vibration", {u"Vibration", u"Vibration", u"Vibración", u"Vibrazione"}},
    {u"Text (restart)", {u"Text (Neustart)", u"Texte (relancer)", u"Texto (reiniciar)", u"Testo (riavviare)"}},
    {u"Voice (restart)", {u"Ton (Neustart)", u"Voix (relancer)", u"Voces (reiniciar)", u"Voci (riavviare)"}},
    {u"English", {u"Englisch", u"Anglais", u"Inglés", u"Inglese"}},
    {u"Russian", {u"Russisch", u"Russe", u"Ruso", u"Russo"}},
    {u"Quit Game", {u"Spiel beenden", u"Quitter le jeu", u"Salir del juego", u"Esci dal gioco"}},
    {u"Achievements", {u"Erfolge", u"Succès", u"Logros", u"Obiettivi"}},
  };
  for (const auto& row : rows) if (row.en == key) return row.localized[active];
  return key;
}

inline const char* Overlay(const char* key) {
  if (active < 0) return key;
  struct Row { std::string_view en; const char* localized[4]; };
  static constexpr Row rows[]{
    {"Achievements", {"Erfolge", "Succès", "Logros", "Obiettivi"}},
    {"All", {"Alle", "Tous", "Todos", "Tutti"}},
    {"Unlocked", {"Freigeschaltet", "Débloqués", "Desbloqueados", "Sbloccati"}},
    {"Locked", {"Gesperrt", "Verrouillés", "Bloqueados", "Bloccati"}},
    {"The achievement catalog is unavailable.", {"Erfolge nicht verfügbar.", "Succès indisponibles.", "Logros no disponibles.", "Obiettivi non disponibili."}},
    {"No achievements in this tab.", {"Keine Erfolge.", "Aucun succès.", "No hay logros.", "Nessun obiettivo."}},
    {"Up / Down - select    Left / Right - tabs    Esc - back", {"Auf / Ab - Auswahl    Links / Rechts - Reiter    Esc - Zurück", "Haut / Bas - choisir    Gauche / Droite - onglets    Échap - retour", "Arriba / Abajo - elegir    Izq. / Der. - pestañas    Esc - volver", "Su / Giù - seleziona    Sinistra / Destra - schede    Esc - indietro"}},
    {"D-pad - select    LB / RB - tabs    B - back", {"Steuerkreuz - Auswahl    LB / RB - Reiter    B - Zurück", "Croix - choisir    LB / RB - onglets    B - retour", "Cruceta - elegir    LB / RB - pestañas    B - volver", "Croce - seleziona    LB / RB - schede    B - indietro"}},
    {"D-pad - select    L1 / R1 - tabs    Circle - back", {"Steuerkreuz - Auswahl    L1 / R1 - Reiter    Kreis - Zurück", "Croix - choisir    L1 / R1 - onglets    Rond - retour", "Cruceta - elegir    L1 / R1 - pestañas    Círculo - volver", "Croce - seleziona    L1 / R1 - schede    Cerchio - indietro"}},
  };
  for (const auto& row : rows) if (row.en == key) return row.localized[active];
  return key;
}
}  // namespace hp5::text
