#pragma once
#include <string_view>
#include <iterator>

namespace locale5 {
struct Language {const char* code; const wchar_t* name;};
inline constexpr Language list[]{
    {"en",L"English"},{"ru",L"Русский"},{"de",L"Deutsch"},
    {"fr",L"Français"},{"es",L"Español"},{"it",L"Italiano"}
};
inline int systemLanguage(LANGID id=GetUserDefaultUILanguage()){
    return PRIMARYLANGID(id)==LANG_RUSSIAN?1:0;
}
inline int selected=systemLanguage();
inline int index(std::string_view code){
    for(int i=0;i<int(std::size(list));++i)if(code==list[i].code)return i;
    return -1;
}
inline const wchar_t* tr(const wchar_t* en,const wchar_t* ru,const wchar_t* de,
                         const wchar_t* fr,const wchar_t* es,const wchar_t* it){
    const wchar_t* labels[]{en,ru,de,fr,es,it};
    return labels[selected];
}
inline Path preference(const Path& base,bool installed){
    return installed?base/"Game/settings/hp5.toml":base/".hp5-cache/language.toml";
}
inline std::string read(const Path& path){
    if(!fs::exists(path))return {};
    check(fs::file_size(path)<4*1024*1024);
    std::ifstream in(path,std::ios::binary);
    check(in.good());
    std::string data(std::istreambuf_iterator<char>{in},{});
    check(!in.bad());return data;
}
inline std::string_view trim(std::string_view s){
    auto i=s.find_first_not_of(" \t\r");
    return i==s.npos?std::string_view{}:s.substr(i,s.find_last_not_of(" \t\r")-i+1);
}
// The game writes one scalar per line. Keep comments, newlines, unrelated
// settings and the legacy language (which may still control voice) verbatim.
struct Config {
    std::string data;
    size_t start=std::string::npos,length=0,insert=std::string::npos;
    int text=-1,legacy=-1,voice=-1;
    explicit Config(const Path& path):data(read(path)){
        std::string_view doc(data);bool hp=false;
        for(size_t pos=doc.starts_with("\xef\xbb\xbf")?3:0;pos<doc.size();){
            auto e=doc.find('\n',pos);
            auto line=doc.substr(pos,e-pos);
            pos=e==doc.npos?doc.size():e+1;
            line=trim(line.substr(0,line.find('#')));
            if(line.starts_with("[")){
                hp=line=="[hp5]";
                if(hp)insert=pos;
                continue;
            }
            auto equal=line.find('=');
            if(!hp||equal==line.npos)continue;
            auto key=trim(line.substr(0,equal)),value=trim(line.substr(equal+1));
            if(key!="language"&&key!="text_language"&&key!="voice_language")continue;
            if(value.size()<2||(value[0]!='\''&&value[0]!='"')||value.back()!=value[0])continue;
            value=value.substr(1,value.size()-2);
            if(key=="language")legacy=index(value);
            else if(key=="voice_language")voice=index(value);
            else{text=index(value);start=value.data()-doc.data();length=value.size();}
        }
    }
    int current()const{return text>=0?text:legacy>=0&&legacy<2?legacy:systemLanguage();}
    void change(int i){
        check(i>=0&&i<int(std::size(list)));
        if(start!=data.npos){data.replace(start,length,list[i].code);return;}
        const std::string nl=data.find("\r\n")==data.npos?"\n":"\r\n";
        if(!data.empty()&&data.back()!='\n'){
            if(insert==data.size())insert+=nl.size();
            data+=nl;
        }
        if(insert==data.npos){data+="[hp5]"+nl;insert=data.size();}
        data.insert(insert,"text_language = '"s+list[i].code+"'"+nl);
    }
};
inline void load(const Path& base,bool installed){
    selected=Config(preference(base,installed)).current();
}
inline void save(const Path& base,bool installed,int i){
    auto file=preference(base,installed);
    Config config(file);config.change(i);
    fs::create_directories(file.parent_path());
    auto tmp=file;tmp+=L".language-"+std::to_wstring(GetCurrentProcessId());
    HANDLE handle=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    check(handle!=INVALID_HANDLE_VALUE);
    DWORD done=0;
    bool ok=WriteFile(handle,config.data.data(),DWORD(config.data.size()),&done,nullptr)&&
            done==config.data.size()&&FlushFileBuffers(handle);
    CloseHandle(handle);
    if(!ok||!MoveFileExW(tmp.c_str(),file.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)){
        DeleteFileW(tmp.c_str());check(false);
    }
    selected=i;
}
inline Str message(const Str& raw){
    if(selected==1)return raw;
    static constexpr const wchar_t* messages[][6]={
        {L"Could not check for updates. Check your connection to GitHub.", L"Не удалось проверить обновления. Проверьте соединение с GitHub.", L"Verbindung zu GitHub prüfen.", L"Vérifiez la connexion à GitHub.", L"Verifica tu conexión a GitHub.", L"Verifica la connessione a GitHub."},
        {L"Download failed. Check the connection and try again.", L"Не удалось загрузить файл. Проверьте сеть и повторите попытку.", L"Download fehlgeschlagen. Verbindung prüfen und erneut versuchen.", L"Échec du téléchargement. Vérifiez la connexion et réessayez.", L"Error de descarga. Comprueba la conexión y reinténtalo.", L"Download non riuscito. Verifica la connessione e riprova."},
        {L"An HTTPS address is required.", L"Нужен адрес HTTPS.", L"HTTPS-Adresse erforderlich.", L"Adresse HTTPS requise.", L"Se requiere una URL HTTPS.", L"È richiesto un indirizzo HTTPS."},
        {L"Release unavailable. Check repository access and publication status.", L"Релиз недоступен. Возможно, репозиторий закрыт или версия ещё не опубликована.", L"Version nicht verfügbar. GitHub-Zugriff und Veröffentlichung prüfen.", L"Version indisponible. Vérifiez l’accès au dépôt et la publication.", L"Versión no disponible. Comprueba el acceso y la publicación.", L"Versione non disponibile. Controlla accesso e pubblicazione."},
        {L"Invalid GitHub version format.", L"Неверный формат версии на GitHub.", L"Ungültiges Versionsformat auf GitHub.", L"Version GitHub non valide.", L"Versión de GitHub no válida.", L"Versione GitHub non valida."},
        {L"No release yet on GitHub.", L"На GitHub ещё нет опубликованной версии.", L"Noch keine Version auf GitHub.", L"Aucune version sur GitHub.", L"Aún no hay versiones en GitHub.", L"Nessuna versione su GitHub."},
        {L"Local build. No GitHub repository configured.", L"Локальная сборка. Репозиторий GitHub пока не указан.", L"Lokaler Build ohne GitHub-Repository.", L"Compilation locale sans dépôt GitHub.", L"Versión local sin repositorio de GitHub.", L"Versione locale senza repository GitHub."},
        {L"Duplicate game files in source.", L"В источнике есть дубликаты игровых файлов.", L"Doppelte Spieldateien in der Quelle.", L"Fichiers de jeu en double.", L"Archivos de juego duplicados.", L"File di gioco duplicati."},
        {L"Invalid default.xex size.", L"Некорректный размер default.xex.", L"Ungültige Größe von default.xex.", L"Taille de default.xex incorrecte.", L"Tamaño incorrecto de default.xex.", L"Dimensione errata di default.xex."},
        {L"Invalid Xbox 360 default.xex.", L"Файл default.xex не является приложением Xbox 360.", L"Ungültige Xbox 360-Datei default.xex.", L"Fichier Xbox 360 default.xex invalide.", L"Archivo default.xex de Xbox 360 no válido.", L"File default.xex Xbox 360 non valido."},
        {L"Corrupt ISO directory.", L"Повреждён каталог файлов ISO.", L"Beschädigtes ISO-Verzeichnis.", L"Répertoire ISO endommagé.", L"Directorio ISO dañado.", L"Directory ISO danneggiata."},
        {L"This edition uses unsupported game code.", L"Код этого издания отличается от проверенных версий. Для него нужно проверить адреса игровых правок.", L"Spielcode dieser Edition nicht unterstützt.", L"Code de cette édition non pris en charge.", L"El código de esta edición no es compatible.", L"Codice di questa edizione non supportato."},
        {L"Path too long. Move the game closer to the drive root.", L"Слишком длинный путь для сборки. Переместите папку с игрой ближе к корню диска.", L"Pfad zu lang. Kürzeren Spielpfad wählen.", L"Chemin du jeu trop long. Déplacez le dossier du jeu.", L"Ruta demasiado larga. Acorta la ruta del juego.", L"Percorso troppo lungo. Sposta la cartella del gioco."},
        {L"Rebuilding requires 8 GiB of free space.", L"Для повторной сборки нужно 8 ГиБ свободного места.", L"Zum Erstellen sind 8 GiB freier Speicher nötig.", L"8 Gio requis pour recompiler.", L"Se necesitan 8 GiB libres para recompilar.", L"Servono 8 GiB per ricompilare."},
        {L"No update available for this version.", L"Нет подходящего обновления для этой версии игры.", L"Kein Update für diese Version.", L"Pas de mise à jour pour cette version.", L"Sin actualización para esta versión.", L"Nessun aggiornamento per questa versione."},
        {L"Xbox 360 data not found in Game.", L"Не найдена установка Xbox 360 в папке Game.", L"Xbox 360-Daten im Ordner Game fehlen.", L"Données Xbox 360 introuvables dans Game.", L"Faltan datos de Xbox 360 en Game.", L"Dati Xbox 360 assenti in Game."},
        {L"Update requires 192 MB of free space.", L"Для обновления нужно 192 МБ свободного места.", L"192 MB für das Update erforderlich.", L"192 Mo requis pour la mise à jour.", L"Se necesitan 192 MB para actualizar.", L"Servono 192 MB per aggiornare."},
        {L"Update failed. Close the game and check write access to Game.", L"Не удалось обновить игру. Закройте её и проверьте права записи в папку Game.", L"Spiel schließen und Schreibzugriff auf Game prüfen.", L"Fermez le jeu et vérifiez les droits sur Game.", L"Cierra el juego y revisa los permisos de Game.", L"Chiudi il gioco e verifica i permessi di Game."},
        {L"Language data verification failed. Check the source.", L"Не удалось проверить локализацию. Проверьте носитель.", L"Sprachdaten fehlerhaft. Quelle prüfen.", L"Données linguistiques invalides. Vérifiez la source.", L"Datos de idioma no válidos. Revisa el origen.", L"Dati lingua non validi. Verifica la sorgente."},
        {L"Recovery incomplete. Backup at ", L"Не удалось вернуть все файлы. Резервная копия: ", L"Wiederherstellung unvollständig. Sicherung unter ", L"Restauration incomplète. Copie dans ", L"Restauración incompleta. Copia en ", L"Ripristino incompleto. Copia in "},
        {L"Archive verification failed · ", L"Не удалось подтвердить целостность архива ", L"Fehlerhafte Datei · ", L"Archive incorrecte · ", L"Error al verificar · ", L"Errore di verifica · "},
        {L"Package ~ unavailable. Place it next to the launcher.", L"Пакет ~ недоступен на сервере. Проверьте доступ к релизу или положите пакет рядом с лаунчером.", L"Paket ~ nicht verfügbar. Neben den Launcher legen.", L"Paquet ~ indisponible. Placez-le à côté du lanceur.", L"Paquete ~ no disponible. Ponlo junto al lanzador.", L"Pacchetto ~ non disponibile. Spostalo accanto al launcher."},
        {L"HTTP ~. Check the published release.", L"Сервер вернул код ~. Проверьте публикацию релиза.", L"HTTP ~. Veröffentlichung prüfen.", L"HTTP ~. Vérifiez la publication.", L"HTTP ~. Comprueba la publicación.", L"HTTP ~. Controlla la pubblicazione."},
        {L"Missing ~. Place the package next to the launcher.", L"Не найден ~. Положите пакет рядом с лаунчером.", L"~ fehlt. Paket neben den Launcher legen.", L"~ introuvable. Placez le paquet à côté du lanceur.", L"Falta ~. Ponlo junto al lanzador.", L"~ mancante. Posiziona il pacchetto accanto al launcher."},
        {L"SHA-256 verification failed for ~.", L"Загруженный пакет ~ не прошёл проверку SHA-256.", L"SHA-256-Prüfung fehlgeschlagen für ~.", L"Erreur SHA-256 pour ~.", L"Error SHA-256 en ~.", L"Errore SHA-256 per ~."},
        {L"Invalid archive directory in ~.", L"Не удалось прочитать каталог ~. Проверьте целостность файла.", L"Ungültiges Verzeichnis in ~.", L"Répertoire invalide dans ~.", L"Directorio no válido en ~.", L"Directory non valida in ~."},
        {L"Unsupported or missing resource ~ in this edition.", L"В этом издании отличается или отсутствует ресурс ~. Нужна другая версия игры или поддержка именно этого издания.", L"Fehlende oder inkompatible Ressource ~.", L"Ressource ~ absente ou incompatible.", L"Recurso ~ ausente o incompatible.", L"Risorsa ~ mancante o incompatibile."},
        {L"Missing ~ in Game.", L"Отсутствует файл ~. Проверьте папку Game.", L"~ im Ordner Game fehlt.", L"~ absent du dossier Game.", L"Falta ~ en Game.", L"~ mancante in Game."},
        {L"Could not open Telegram.", L"Не удалось открыть Telegram.", L"Telegram konnte nicht geöffnet werden.", L"Impossible d’ouvrir Telegram.", L"No se pudo abrir Telegram.", L"Impossibile aprire Telegram."},
        {L"Unable to check for updates.", L"Не удалось проверить обновления.", L"Updatesuche fehlgeschlagen.", L"Vérification impossible.", L"No se pudieron buscar actualizaciones.", L"Impossibile verificare gli aggiornamenti."},
        {L"Could not install the game.", L"Не удалось установить игру.", L"Installation fehlgeschlagen.", L"Installation impossible.", L"Error de instalación.", L"Installazione non riuscita."},
        {L"Check folder access, disk space and package integrity.", L"Проверьте доступ к папке, свободное место и целостность пакетов.", L"Ordnerzugriff, Speicherplatz und Pakete prüfen.", L"Vérifiez l’accès au dossier, l’espace disque et les paquets.", L"Comprueba el acceso, el espacio y los paquetes.", L"Verifica l’accesso, lo spazio e i pacchetti."},
        {L"Update failed. Check folder access and disk space.", L"Не удалось обновить игру. Проверьте доступ к папке и свободное место.", L"Update fehlgeschlagen. Ordnerzugriff und Speicherplatz prüfen.", L"Échec de mise à jour. Vérifiez le dossier et l’espace disque.", L"Error al actualizar. Comprueba permisos y espacio.", L"Aggiornamento non riuscito. Controlla permessi e spazio."},
        {L"A network connection is required.", L"Не удалось подключиться. Проверьте доступ к сети.", L"Netzwerkverbindung prüfen.", L"Vérifiez la connexion réseau.", L"Comprueba la conexión.", L"Verifica la connessione."},
        {L"No Xbox 360 partition with default.xex found. Select an extracted game folder.", L"В ISO не найден раздел Xbox 360 с default.xex. Можно указать распакованную папку.", L"Keine Xbox 360-Partition mit default.xex gefunden. Entpackten Ordner wählen.", L"Partition Xbox 360 avec default.xex introuvable. Sélectionnez le dossier extrait.", L"No se encontró la partición de Xbox 360 con default.xex. Elige la carpeta extraída.", L"Partizione Xbox 360 con default.xex non trovata. Seleziona la cartella estratta."},
        {L"Installation needs 22 GiB of free space.", L"Для установки нужно 22 ГиБ свободного места.", L"22 GiB freier Speicher benötigt.", L"22 Gio d’espace libre requis.", L"Se necesitan 22 GiB libres.", L"Servono 22 GiB di spazio libero."},
        {L"Build failed. See build.log next to the launcher.", L"Ошибка сборки. Подробности в build.log рядом с лаунчером.", L"Fehler beim Erstellen. Siehe build.log.", L"Échec de compilation. Voir build.log.", L"Error de compilación. Consulta build.log.", L"Compilazione fallita. Vedi build.log."},
        {L"Folder path too long. Move the launcher to a shorter path.", L"Слишком длинный путь. Выберите более короткое имя папки для лаунчера.", L"Pfad zu lang. Kürzeren Pfad wählen.", L"Chemin trop long. Choisissez un chemin plus court.", L"Ruta demasiado larga. Elige una más corta.", L"Percorso troppo lungo. Scegline uno più breve."},
        {L"Missing game file · ", L"В корне игры отсутствует ", L"Fehlende Datei · ", L"Fichier absent · ", L"Falta el archivo · ", L"File mancante · "},
        {L"This game requires the Xbox 360 edition of Harry Potter and the Order of the Phoenix (Title ID 45410819).", L"Нужна Xbox 360-версия Harry Potter and the Order of the Phoenix (Title ID 45410819).", L"Xbox 360-Version des Spiels erforderlich (Title ID 45410819).", L"Édition Xbox 360 requise (Title ID 45410819).", L"Se necesita la edición Xbox 360 (Title ID 45410819).", L"Edizione Xbox 360 richiesta (Title ID 45410819)."},
        {L"The Game folder already exists. Choose a different folder.", L"Папка Game уже существует. Установка в неё запрещена во избежание потери данных.", L"Ordner Game existiert bereits. Anderen Ordner wählen.", L"Le dossier Game existe déjà. Choisissez un autre dossier.", L"La carpeta Game ya existe. Elige otra.", L"La cartella Game esiste già. Scegline un’altra."},
    };
    for(auto& row:messages){
        const std::wstring_view pattern=row[1];
        auto split=pattern.find(L'~');
        if(split==pattern.npos){
            if(raw.starts_with(pattern))return row[selected]+raw.substr(pattern.size());
        }else if(raw.size()+1>=pattern.size()&&raw.starts_with(pattern.substr(0,split))&&raw.ends_with(pattern.substr(split+1))){
            Str localized=row[selected];
            localized.replace(localized.find(L'~'),1,raw.substr(split,raw.size()+1-pattern.size()));
            return localized;
        }
    }
    return raw;
}
inline Str progressLabel(Str status,int progress,bool update){
    if(selected==1)return status;
    if(progress<22)return tr(L"Checking game files",L"Проверка файлов игры",L"Spieldateien prüfen",L"Vérification des fichiers",L"Verificando archivos",L"Verifica file");
    if(progress<40){
        if(status.starts_with(L"Проверка"))
            return tr(L"Checking build tools",L"Проверка инструментов",L"Werkzeuge prüfen",L"Vérification des outils",L"Verificando herramientas",L"Verifica strumenti");
        Str label=tr(L"Downloading build tools",L"Загрузка инструментов",L"Werkzeuge herunterladen",L"Téléchargement des outils",L"Descargando herramientas",L"Download strumenti");
        auto units=status.rfind(L" МБ"),start=status.rfind(L"  ·  ");
        if(units!=Str::npos&&start!=Str::npos&&units>start)
            return label+status.substr(start,units-start)+(selected==3?L" Mo":L" MB");
        return label;
    }
    if(progress<55)return tr(L"Preparing build tools",L"Подготовка инструментов",L"Werkzeuge vorbereiten",L"Préparation des outils",L"Preparando herramientas",L"Preparazione strumenti");
    if(progress<80)return tr(L"Compiling game",L"Сборка игры",L"Spiel kompilieren",L"Compilation du jeu",L"Compilando el juego",L"Compilazione del gioco");
    if(!update&&progress<96)return tr(L"Installing languages",L"Установка языков",L"Sprachen installieren",L"Installation des langues",L"Instalando idiomas",L"Installazione lingue");
    return tr(L"Finishing installation",L"Завершение установки",L"Installation abschließen",L"Fin de l’installation",L"Finalizando instalación",L"Fine installazione");
}
} // namespace locale5
