#include "http_server.h"
#include "../ui/noxon_ui.h"

/* Keep these instructions readable while the radio is off. Relative links
 * return to the console on both the radio and the simulator's /geraet/. */
#define RECOVERY_PAGE(lang, title, back, first, backup, boot, lan, reset, ip, update, power) \
    "<!doctype html><html lang=" lang "><meta charset=utf-8>" \
    "<meta name=viewport content='width=device-width, initial-scale=1'>" \
    "<title>" title " · openNoxon</title><style>" \
    "html{font:16px/1.5 system-ui,sans-serif;background:#edf2f7;color:#15283a}" \
    "body{max-width:40rem;margin:auto;padding:1rem;overflow-wrap:anywhere}" \
    "a{color:#205199;text-underline-offset:.18em}" \
    "h1,h2{color:#183964;line-height:1.2}h1{font-size:1.6rem}h2{font-size:1.15rem;margin:0}" \
    "section{background:white;border:1px solid #c9d6e3;border-radius:.65rem;padding:1rem;margin:1rem 0}" \
    "p,ol{margin:.65rem 0 0}ol{padding-left:1.35rem}li+li{margin-top:.65rem}" \
    "li::marker{font-weight:bold;color:#205199}strong{color:#8a3400}</style>" \
    "<body><a href='../'>&larr; " back "</a><main><h1>" title "</h1>" \
    "<section><h2>" first "</h2><p>" backup "</p></section>" \
    "<section><h2>" boot "</h2><ol><li>" lan "</li><li>" reset "</li><li>" ip \
    "</li><li>" update "</li></ol><p><strong>" power "</strong></p></section></main></body></html>"

static const char *const pages[NX_LANGUAGE_COUNT] = {
    [NX_LANG_DE] = RECOVERY_PAGE("de", "Firmware und Wiederherstellung", "Zurück zu openNoxon",
        "Vor dem Update sichern",
        "Wähle zuerst <a href='../#exportSettings'>Geräteinfo → Einstellungen exportieren</a>. "
        "Die JSON-Datei dokumentiert deine Einstellungen ohne WiFi-Schlüssel. "
        "Um die Sender später wieder einzulesen, wähle zusätzlich "
        "<a href='../#exportCsv'>Sender → CSV exportieren</a>.",
        "Bootloader 6856 starten",
        "Verbinde den NOXON per LAN-Kabel mit dem Router. Schalte ihn hinten am Netzschalter aus.",
        "Halte die Reset-Taste gedrückt und schalte das Radio wieder ein. "
        "<strong>Lass Reset etwa eine Sekunde nach dem Einschalten los.</strong> "
        "Längeres Drücken kann die Einstellungen löschen.",
        "Warte, bis der Router per DHCP eine IP-Adresse vergibt. Sieh im Router nach der aktuellen "
        "LAN-Adresse des NOXON und öffne sie im Browser. Sie kann von der WiFi-Adresse abweichen.",
        "Wähle auf der Seite „Firmware Update“ die passende entpackte .bcd-Datei. "
        "Prüfe die angezeigte Version und bestätige das Update.",
        "Lass das Radio bis zum automatischen Neustart eingeschaltet."),
    [NX_LANG_EN] = RECOVERY_PAGE("en", "Firmware and recovery", "Back to openNoxon",
        "Back up before updating",
        "First select <a href='../#exportSettings'>Device info → Export settings</a>. "
        "The JSON file records your settings without the WiFi password. "
        "To import your stations again later, also select "
        "<a href='../#exportCsv'>Stations → Export CSV</a>.",
        "Start Bootloader 6856",
        "Connect the NOXON to your router with an Ethernet cable. Turn it off using the rear power switch.",
        "Hold down Reset and turn the radio back on. "
        "<strong>Release Reset about one second after switching on.</strong> "
        "Holding it longer may erase your settings.",
        "Wait for the router to assign an IP address via DHCP. Look up the NOXON’s current Ethernet "
        "address on the router and open it in your browser. It may differ from the WiFi address.",
        "On the “Firmware Update” page, select the matching .bcd file extracted from the archive. "
        "Check the version shown and confirm the update.",
        "Keep the radio on until it restarts automatically."),
    [NX_LANG_ES] = RECOVERY_PAGE("es", "Firmware y recuperación", "Volver a openNoxon",
        "Guarda una copia antes de actualizar",
        "Primero selecciona <a href='../#exportSettings'>Información del dispositivo → Exportar ajustes</a>. "
        "El archivo JSON recoge los ajustes sin la contraseña WiFi. "
        "Para volver a importar las emisoras, selecciona también "
        "<a href='../#exportCsv'>Emisoras → Exportar CSV</a>.",
        "Iniciar el gestor de arranque 6856",
        "Conecta el NOXON al router con un cable Ethernet. Apágalo con el interruptor trasero.",
        "Mantén pulsado el botón Reset y vuelve a encender la radio. "
        "<strong>Suelta Reset aproximadamente un segundo después de encenderla.</strong> "
        "Si lo mantienes pulsado más tiempo, se pueden borrar los ajustes.",
        "Espera a que el router asigne una dirección IP por DHCP. Busca en el router la IP actual "
        "del NOXON por Ethernet y ábrela en el navegador. Puede ser distinta de la IP de la red WiFi.",
        "En «Firmware Update», selecciona el archivo .bcd adecuado y descomprimido. "
        "Comprueba la versión que aparece y confirma la actualización.",
        "Deja la radio encendida hasta que se reinicie automáticamente."),
    [NX_LANG_FR] = RECOVERY_PAGE("fr", "Micrologiciel et restauration", "Retour à openNoxon",
        "Sauvegarder avant la mise à jour",
        "Sélectionnez d’abord <a href='../#exportSettings'>Infos sur l’appareil → Exporter les réglages</a>. "
        "Le fichier JSON répertorie les réglages sans le mot de passe WiFi. "
        "Pour pouvoir réimporter les stations, sélectionnez aussi "
        "<a href='../#exportCsv'>Stations → Exporter en CSV</a>.",
        "Démarrer le chargeur d’amorçage 6856",
        "Branchez le NOXON au routeur avec un câble Ethernet. Éteignez la radio avec l’interrupteur à l’arrière.",
        "Maintenez le bouton Reset enfoncé et rallumez la radio. "
        "<strong>Relâchez Reset environ une seconde après la mise sous tension.</strong> "
        "Un appui prolongé risque d’effacer les réglages.",
        "Attendez que le routeur attribue une adresse IP par DHCP. Relevez l’adresse IP Ethernet "
        "du NOXON sur le routeur et ouvrez-la dans le navigateur. Elle peut différer de l’adresse WiFi.",
        "Sur la page « Firmware Update », sélectionnez le fichier .bcd adapté, extrait de l’archive. "
        "Vérifiez la version affichée et confirmez la mise à jour.",
        "Laissez la radio allumée jusqu’au redémarrage automatique.")
};

const char *nx_web_recovery_page(void)
{
    return pages[nx_language()];
}
