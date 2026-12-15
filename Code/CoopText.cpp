#include "StdAfx.h"
#include "CoopText.h"
#include <ICmdLine.h>

// Co-op menu and message texts in every language the game ships with. The
// game's own words (difficulty, friendly fire, connect, join game) are copied
// from its localization tables so both menus use the same terms.
namespace
{
const char* const Languages[] = { "English", "Turkish", "German", "French", "Italian", "Spanish", "Russian", "Polish", "Czech", "Hungarian", "Japanese" };
const int LanguageCount = int(sizeof(Languages) / sizeof(Languages[0]));

struct SText { const char* key; const char* text[LanguageCount]; };

const SText Texts[] = {
    { "host_title", {
        "HOST A GAME", // English
        "OYUN KUR", // Turkish
        "SPIEL HOSTEN", // German
        "HÉBERGER UNE PARTIE", // French
        "OSPITA PARTITA", // Italian
        "ALOJAR PARTIDA", // Spanish
        "СОЗДАНИЕ ИГРЫ", // Russian
        "ZAŁÓŻ GRĘ", // Polish
        "ZALOŽIT HRU", // Czech
        "JÁTÉK INDÍTÁSA", // Hungarian
        "ゲームをホスト", // Japanese
    } },
    { "btn_host", {
        "HOST GAME", // English
        "OYUNU KUR", // Turkish
        "SPIEL HOSTEN", // German
        "HÉBERGER", // French
        "OSPITA", // Italian
        "ALOJAR", // Spanish
        "СОЗДАТЬ ИГРУ", // Russian
        "ZAŁÓŻ GRĘ", // Polish
        "ZALOŽIT HRU", // Czech
        "INDÍTÁS", // Hungarian
        "ホスト開始", // Japanese
    } },
    { "your_address", {
        "YOUR ADDRESS", // English
        "SENİN ADRESİN", // Turkish
        "DEINE ADRESSE", // German
        "VOTRE ADRESSE", // French
        "IL TUO INDIRIZZO", // Italian
        "TU DIRECCIÓN", // Spanish
        "ВАШ АДРЕС", // Russian
        "TWÓJ ADRES", // Polish
        "TVOJE ADRESA", // Czech
        "SAJÁT CÍM", // Hungarian
        "あなたのアドレス", // Japanese
    } },
    { "ip_address", {
        "IP ADDRESS", // English
        "IP ADRESİ", // Turkish
        "IP-ADRESSE", // German
        "ADRESSE IP", // French
        "INDIRIZZO IP", // Italian
        "DIRECCIÓN IP", // Spanish
        "IP-АДРЕС", // Russian
        "ADRES IP", // Polish
        "IP ADRESA", // Czech
        "IP-CÍM", // Hungarian
        "IPアドレス", // Japanese
    } },
    { "ff_hint", {
        "Between players only", // English
        "Yalnız oyuncular arasında", // Turkish
        "Nur zwischen Spielern", // German
        "Entre joueurs uniquement", // French
        "Solo tra giocatori", // Italian
        "Solo entre jugadores", // Spanish
        "Только между игроками", // Russian
        "Tylko między graczami", // Polish
        "Pouze mezi hráči", // Czech
        "Csak a játékosok között", // Hungarian
        "プレイヤー間のみ", // Japanese
    } },
    { "show_kills", {
        "SHOW KILLS", // English
        "ÖLDÜRMELERİ GÖSTER", // Turkish
        "ABSCHÜSSE ANZEIGEN", // German
        "AFFICHER LES ÉLIMINATIONS", // French
        "MOSTRA UCCISIONI", // Italian
        "MOSTRAR BAJAS", // Spanish
        "ПОКАЗ УБИЙСТВ", // Russian
        "POKAZUJ ZABÓJSTWA", // Polish
        "ZOBRAZIT ZABITÍ", // Czech
        "ÖLÉSEK MUTATÁSA", // Hungarian
        "キル表示", // Japanese
    } },
    { "show_kills_hint", {
        "Kill feed, as in multiplayer", // English
        "Çok oyunculudaki gibi bildirim", // Turkish
        "Abschussliste wie im Mehrspieler", // German
        "Liste des éliminations du multi", // French
        "Elenco uccisioni del multigiocatore", // Italian
        "Lista de bajas del multijugador", // Spanish
        "Список убийств, как в сетевой игре", // Russian
        "Lista zabójstw jak w grze sieciowej", // Polish
        "Seznam zabití jako v multiplayeru", // Czech
        "Öléslista, mint többjátékos módban", // Hungarian
        "マルチプレイと同じキルログ", // Japanese
    } },
    { "difficulty", {
        "DIFFICULTY", // English
        "ZORLUK", // Turkish
        "SCHWIERIGKEIT", // German
        "DIFFICULTÉ", // French
        "DIFFICOLTÀ", // Italian
        "DIFICULTAD", // Spanish
        "СЛОЖНОСТЬ", // Russian
        "TRUDNOŚĆ", // Polish
        "OBTÍŽNOST", // Czech
        "NEHÉZSÉG", // Hungarian
        "難易度", // Japanese
    } },
    { "select_chapter", {
        "SELECT CHAPTER", // English
        "BÖLÜM SEÇ", // Turkish
        "KAPITEL WÄHLEN", // German
        "CHOISIR UN CHAPITRE", // French
        "SCEGLI CAPITOLO", // Italian
        "ELEGIR CAPÍTULO", // Spanish
        "ВЫБОР ГЛАВЫ", // Russian
        "WYBIERZ ROZDZIAŁ", // Polish
        "VÝBĚR KAPITOLY", // Czech
        "FEJEZET VÁLASZTÁSA", // Hungarian
        "チャプター選択", // Japanese
    } },
    { "campaign", {
        "CAMPAIGN", // English
        "KAMPANYA", // Turkish
        "KAMPAGNE", // German
        "CAMPAGNE", // French
        "CAMPAGNA", // Italian
        "CAMPAÑA", // Spanish
        "КАМПАНИЯ", // Russian
        "KAMPANIA", // Polish
        "KAMPAŇ", // Czech
        "HADJÁRAT", // Hungarian
        "キャンペーン", // Japanese
    } },
    { "details", {
        "DETAILS", // English
        "AYRINTILAR", // Turkish
        "DETAILS", // German
        "DÉTAILS", // French
        "DETTAGLI", // Italian
        "DETALLES", // Spanish
        "ПОДРОБНОСТИ", // Russian
        "SZCZEGÓŁY", // Polish
        "PODROBNOSTI", // Czech
        "RÉSZLETEK", // Hungarian
        "詳細", // Japanese
    } },
    { "description", {
        "DESCRIPTION", // English
        "AÇIKLAMA", // Turkish
        "BESCHREIBUNG", // German
        "DESCRIPTION", // French
        "DESCRIZIONE", // Italian
        "DESCRIPCIÓN", // Spanish
        "ОПИСАНИЕ", // Russian
        "OPIS", // Polish
        "POPIS", // Czech
        "LEÍRÁS", // Hungarian
        "説明", // Japanese
    } },
    { "host_hint", {
        "To host, pick a chapter on the right and press HOST GAME. Your friend types the address from your YOUR ADDRESS line under JOIN GAME and presses CONNECT. If you are on different networks, forward UDP port 64087 to the host's computer.", // English
        "Kurmak için sağdan bölümü seç ve OYUNU KUR'a bas; arkadaşın OYUNA KATIL bölümüne SENİN ADRESİN satırındaki adresi yazıp BAĞLAN'a basar. Farklı ağlardaysanız 64087 UDP bağlantı noktasını kuran bilgisayara yönlendirin.", // Turkish
        "Zum Hosten rechts ein Kapitel wählen und SPIEL HOSTEN drücken. Dein Freund gibt unter SPIEL BEITRETEN die Adresse aus deiner Zeile DEINE ADRESSE ein und drückt VERBINDEN. In verschiedenen Netzwerken muss UDP-Port 64087 an den Host-Computer weitergeleitet werden.", // German
        "Pour héberger, choisissez un chapitre à droite et appuyez sur HÉBERGER. Votre ami saisit dans REJOINDRE l'adresse de votre ligne VOTRE ADRESSE et appuie sur CONNEXION. Si vous êtes sur des réseaux différents, redirigez le port UDP 64087 vers l'ordinateur de l'hôte.", // French
        "Per ospitare, scegli un capitolo a destra e premi OSPITA. Il tuo amico inserisce in ENTRA l'indirizzo della tua riga IL TUO INDIRIZZO e preme CONNETTI. Se siete su reti diverse, inoltra la porta UDP 64087 al computer di chi ospita.", // Italian
        "Para alojar, elige un capítulo a la derecha y pulsa ALOJAR. Tu amigo escribe en UNIRSE A PARTIDA la dirección de tu línea TU DIRECCIÓN y pulsa CONECTAR. Si estáis en redes distintas, redirige el puerto UDP 64087 al ordenador del anfitrión.", // Spanish
        "Чтобы создать игру, выберите главу справа и нажмите СОЗДАТЬ ИГРУ. Ваш друг вводит в разделе ПРИСОЕДИНИТЬСЯ адрес из вашей строки ВАШ АДРЕС и нажимает СОЕДИНЕНИЕ. Если вы в разных сетях, перенаправьте UDP-порт 64087 на компьютер организатора.", // Russian
        "Aby założyć grę, wybierz rozdział po prawej i naciśnij ZAŁÓŻ GRĘ. Twój znajomy wpisuje w sekcji DOŁĄCZ DO GRY adres z twojego wiersza TWÓJ ADRES i naciska PODŁĄCZ. Jeśli jesteście w różnych sieciach, przekieruj port UDP 64087 na komputer gospodarza.", // Polish
        "Pro založení hry vyber vpravo kapitolu a stiskni ZALOŽIT HRU. Tvůj přítel zadá v části PŘIPOJIT KE HŘE adresu z tvého řádku TVOJE ADRESA a stiskne PŘIPOJIT. Pokud jste v různých sítích, přesměruj UDP port 64087 na počítač hostitele.", // Czech
        "Indításhoz válassz jobb oldalt egy fejezetet, és nyomd meg az INDÍTÁS gombot. A barátod a CSATLAKOZÁS részben beírja a SAJÁT CÍM sorodban látható címet, majd megnyomja a KAPCSOLÓDÁS gombot. Ha különböző hálózaton vagytok, irányítsd át az UDP 64087-es portot a gazda gépére.", // Hungarian
        "ホストするには右側でチャプターを選び、「ホスト開始」を押してください。フレンドは「ゲームに参加」に「あなたのアドレス」の行に表示されたアドレスを入力し、「接続」を押します。別のネットワークにいる場合は、UDPポート64087をホストのPCに転送してください。", // Japanese
    } },
    { "err_select", {
        "First pick a chapter from the list on the right.", // English
        "Önce sağdaki listeden bir bölüm seç.", // Turkish
        "Wähle zuerst rechts ein Kapitel aus der Liste.", // German
        "Choisissez d'abord un chapitre dans la liste de droite.", // French
        "Scegli prima un capitolo dall'elenco a destra.", // Italian
        "Primero elige un capítulo de la lista de la derecha.", // Spanish
        "Сначала выберите главу в списке справа.", // Russian
        "Najpierw wybierz rozdział z listy po prawej.", // Polish
        "Nejprve vyber kapitolu ze seznamu vpravo.", // Czech
        "Előbb válassz egy fejezetet a jobb oldali listából.", // Hungarian
        "まず右側のリストからチャプターを選んでください。", // Japanese
    } },
    { "err_password", {
        "The password cannot contain spaces or double quotes.", // English
        "Şifre boşluk veya çift tırnak içeremez.", // Turkish
        "Das Passwort darf keine Leerzeichen oder doppelten Anführungszeichen enthalten.", // German
        "Le mot de passe ne peut contenir ni espaces ni guillemets doubles.", // French
        "La password non può contenere spazi o virgolette doppie.", // Italian
        "La contraseña no puede contener espacios ni comillas dobles.", // Spanish
        "Пароль не может содержать пробелы или двойные кавычки.", // Russian
        "Hasło nie może zawierać spacji ani cudzysłowów.", // Polish
        "Heslo nesmí obsahovat mezery ani dvojité uvozovky.", // Czech
        "A jelszó nem tartalmazhat szóközt vagy idézőjelet.", // Hungarian
        "パスワードにスペースやダブルクォーテーションは使えません。", // Japanese
    } },
    { "err_join_address", {
        "In the IP ADDRESS box, type the address shown on the YOUR ADDRESS line of the friend hosting the game.", // English
        "IP ADRESİ kutusuna oyunu kuran arkadaşının ekranında SENİN ADRESİN satırında yazan adresi yaz.", // Turkish
        "Gib im Feld IP-ADRESSE die Adresse ein, die beim hostenden Freund in der Zeile DEINE ADRESSE steht.", // German
        "Dans le champ ADRESSE IP, saisissez l'adresse affichée sur la ligne VOTRE ADRESSE de l'ami qui héberge la partie.", // French
        "Nel campo INDIRIZZO IP inserisci l'indirizzo che compare nella riga IL TUO INDIRIZZO dell'amico che ospita la partita.", // Italian
        "En el campo DIRECCIÓN IP, escribe la dirección que aparece en la línea TU DIRECCIÓN del amigo que aloja la partida.", // Spanish
        "В поле IP-АДРЕС введите адрес из строки ВАШ АДРЕС на экране друга, создавшего игру.", // Russian
        "W polu ADRES IP wpisz adres widoczny w wierszu TWÓJ ADRES u znajomego, który założył grę.", // Polish
        "Do pole IP ADRESA zadej adresu, kterou má přítel zakládající hru na řádku TVOJE ADRESA.", // Czech
        "Az IP-CÍM mezőbe írd be azt a címet, amely a játékot indító barátod SAJÁT CÍM sorában látható.", // Hungarian
        "「IPアドレス」欄に、ホストしているフレンドの「あなたのアドレス」の行に表示されたアドレスを入力してください。", // Japanese
    } },
    { "detail_chapter", {
        "CHAPTER: {0} / {1}", // English
        "BÖLÜM: {0} / {1}", // Turkish
        "KAPITEL: {0} / {1}", // German
        "CHAPITRE : {0} / {1}", // French
        "CAPITOLO: {0} / {1}", // Italian
        "CAPÍTULO: {0} / {1}", // Spanish
        "ГЛАВА: {0} / {1}", // Russian
        "ROZDZIAŁ: {0} / {1}", // Polish
        "KAPITOLA: {0} / {1}", // Czech
        "FEJEZET: {0} / {1}", // Hungarian
        "チャプター: {0} / {1}", // Japanese
    } },
    { "detail_status", {
        "STATUS: {0}", // English
        "DURUM: {0}", // Turkish
        "STATUS: {0}", // German
        "ÉTAT : {0}", // French
        "STATO: {0}", // Italian
        "ESTADO: {0}", // Spanish
        "СОСТОЯНИЕ: {0}", // Russian
        "STAN: {0}", // Polish
        "STAV: {0}", // Czech
        "ÁLLAPOT: {0}", // Hungarian
        "状態: {0}", // Japanese
    } },
    { "detail_playable", {
        "PLAYABLE", // English
        "OYNANABİLİR", // Turkish
        "SPIELBAR", // German
        "JOUABLE", // French
        "GIOCABILE", // Italian
        "JUGABLE", // Spanish
        "ДОСТУПНА", // Russian
        "DOSTĘPNY", // Polish
        "HRATELNÁ", // Czech
        "JÁTSZHATÓ", // Hungarian
        "プレイ可能", // Japanese
    } },
    { "detail_soon", {
        "COMING SOON", // English
        "YAKINDA", // Turkish
        "DEMNÄCHST", // German
        "BIENTÔT", // French
        "IN ARRIVO", // Italian
        "PRÓXIMAMENTE", // Spanish
        "СКОРО", // Russian
        "WKRÓTCE", // Polish
        "JIŽ BRZY", // Czech
        "HAMAROSAN", // Hungarian
        "近日公開", // Japanese
    } },
    { "detail_players", {
        "PLAYERS: 2 - {0}", // English
        "OYUNCU: 2 - {0}", // Turkish
        "SPIELER: 2 - {0}", // German
        "JOUEURS : 2 - {0}", // French
        "GIOCATORI: 2 - {0}", // Italian
        "JUGADORES: 2 - {0}", // Spanish
        "ИГРОКИ: 2 - {0}", // Russian
        "GRACZE: 2 - {0}", // Polish
        "HRÁČI: 2 - {0}", // Czech
        "JÁTÉKOSOK: 2 - {0}", // Hungarian
        "プレイヤー: 2 - {0}", // Japanese
    } },
    { "detail_difficulty", {
        "DIFFICULTY: {0}", // English
        "ZORLUK: {0}", // Turkish
        "SCHWIERIGKEIT: {0}", // German
        "DIFFICULTÉ : {0}", // French
        "DIFFICOLTÀ: {0}", // Italian
        "DIFICULTAD: {0}", // Spanish
        "СЛОЖНОСТЬ: {0}", // Russian
        "TRUDNOŚĆ: {0}", // Polish
        "OBTÍŽNOST: {0}", // Czech
        "NEHÉZSÉG: {0}", // Hungarian
        "難易度: {0}", // Japanese
    } },
    { "lobby", {
        "LOBBY", // English
        "LOBİ", // Turkish
        "LOBBY", // German
        "SALON", // French
        "LOBBY", // Italian
        "SALA", // Spanish
        "ЛОББИ", // Russian
        "LOBBY", // Polish
        "LOBBY", // Czech
        "LOBBY", // Hungarian
        "ロビー", // Japanese
    } },
    { "chapter", {
        "CHAPTER", // English
        "BÖLÜM", // Turkish
        "KAPITEL", // German
        "CHAPITRE", // French
        "CAPITOLO", // Italian
        "CAPÍTULO", // Spanish
        "ГЛАВА", // Russian
        "ROZDZIAŁ", // Polish
        "KAPITOLA", // Czech
        "FEJEZET", // Hungarian
        "チャプター", // Japanese
    } },
    { "ready_count", {
        "READY", // English
        "HAZIR OLAN", // Turkish
        "BEREIT", // German
        "PRÊTS", // French
        "PRONTI", // Italian
        "LISTOS", // Spanish
        "ГОТОВЫ", // Russian
        "GOTOWI", // Polish
        "PŘIPRAVENI", // Czech
        "KÉSZEN", // Hungarian
        "準備完了", // Japanese
    } },
    { "players_title", {
        "PLAYERS", // English
        "OYUNCULAR", // Turkish
        "SPIELER", // German
        "JOUEURS", // French
        "GIOCATORI", // Italian
        "JUGADORES", // Spanish
        "ИГРОКИ", // Russian
        "GRACZE", // Polish
        "HRÁČI", // Czech
        "JÁTÉKOSOK", // Hungarian
        "プレイヤー", // Japanese
    } },
    { "player", {
        "PLAYER", // English
        "OYUNCU", // Turkish
        "SPIELER", // German
        "JOUEUR", // French
        "GIOCATORE", // Italian
        "JUGADOR", // Spanish
        "ИГРОК", // Russian
        "GRACZ", // Polish
        "HRÁČ", // Czech
        "JÁTÉKOS", // Hungarian
        "プレイヤー", // Japanese
    } },
    { "status", {
        "STATUS", // English
        "DURUM", // Turkish
        "STATUS", // German
        "ÉTAT", // French
        "STATO", // Italian
        "ESTADO", // Spanish
        "СОСТОЯНИЕ", // Russian
        "STAN", // Polish
        "STAV", // Czech
        "ÁLLAPOT", // Hungarian
        "状態", // Japanese
    } },
    { "lobby_fetching", {
        "Getting lobby information...", // English
        "Lobi bilgileri alınıyor...", // Turkish
        "Lobby-Informationen werden abgerufen...", // German
        "Récupération des informations du salon...", // French
        "Recupero delle informazioni della lobby...", // Italian
        "Obteniendo información de la sala...", // Spanish
        "Получение данных лобби...", // Russian
        "Pobieranie informacji o lobby...", // Polish
        "Načítání informací o lobby...", // Czech
        "Lobbyadatok lekérése...", // Hungarian
        "ロビー情報を取得しています...", // Japanese
    } },
    { "btn_ready", {
        "I'M READY", // English
        "HAZIRIM", // Turkish
        "BEREIT", // German
        "JE SUIS PRÊT", // French
        "SONO PRONTO", // Italian
        "ESTOY LISTO", // Spanish
        "Я ГОТОВ", // Russian
        "JESTEM GOTÓW", // Polish
        "JSEM PŘIPRAVEN", // Czech
        "KÉSZEN ÁLLOK", // Hungarian
        "準備完了", // Japanese
    } },
    { "btn_not_ready", {
        "NOT READY", // English
        "HAZIR DEĞİLİM", // Turkish
        "NICHT BEREIT", // German
        "PAS PRÊT", // French
        "NON PRONTO", // Italian
        "NO ESTOY LISTO", // Spanish
        "НЕ ГОТОВ", // Russian
        "NIE JESTEM GOTÓW", // Polish
        "NEJSEM PŘIPRAVEN", // Czech
        "NEM ÁLLOK KÉSZEN", // Hungarian
        "準備取消", // Japanese
    } },
    { "state_loading", {
        "LOADING", // English
        "YÜKLENİYOR", // Turkish
        "LÄDT", // German
        "CHARGEMENT", // French
        "CARICAMENTO", // Italian
        "CARGANDO", // Spanish
        "ЗАГРУЗКА", // Russian
        "WCZYTYWANIE", // Polish
        "NAČÍTÁ", // Czech
        "TÖLTŐDIK", // Hungarian
        "ロード中", // Japanese
    } },
    { "state_waiting", {
        "WAITING", // English
        "BEKLİYOR", // Turkish
        "WARTET", // German
        "EN ATTENTE", // French
        "IN ATTESA", // Italian
        "ESPERANDO", // Spanish
        "ОЖИДАНИЕ", // Russian
        "CZEKA", // Polish
        "ČEKÁ", // Czech
        "VÁR", // Hungarian
        "待機中", // Japanese
    } },
    { "state_ready", {
        "READY", // English
        "HAZIR", // Turkish
        "BEREIT", // German
        "PRÊT", // French
        "PRONTO", // Italian
        "LISTO", // Spanish
        "ГОТОВ", // Russian
        "GOTÓW", // Polish
        "PŘIPRAVEN", // Czech
        "KÉSZEN", // Hungarian
        "準備完了", // Japanese
    } },
    { "player_n", {
        "PLAYER {0}", // English
        "OYUNCU {0}", // Turkish
        "SPIELER {0}", // German
        "JOUEUR {0}", // French
        "GIOCATORE {0}", // Italian
        "JUGADOR {0}", // Spanish
        "ИГРОК {0}", // Russian
        "GRACZ {0}", // Polish
        "HRÁČ {0}", // Czech
        "{0}. JÁTÉKOS", // Hungarian
        "プレイヤー{0}", // Japanese
    } },
    { "hint_wait_friend", {
        "Waiting for your friend. They must type {0} into the IP ADDRESS box on the CREATE GAME screen and press CONNECT. If they cannot connect, Alt+Tab and allow Windows Firewall access on this computer.", // English
        "Arkadaşın bekleniyor. OYUN YARAT ekranındaki IP ADRESİ kutusuna {0} yazıp BAĞLAN'a basmalı. Bağlanamazsa Alt+Tab ile bu bilgisayardaki Windows Güvenlik Duvarı iznini onayla.", // Turkish
        "Warte auf deinen Freund. Er muss im Bildschirm SPIEL ERSTELLEN {0} in das Feld IP-ADRESSE eingeben und VERBINDEN drücken. Klappt die Verbindung nicht, wechsle mit Alt+Tab und erlaube den Zugriff in der Windows-Firewall dieses Computers.", // German
        "En attente de votre ami. Il doit saisir {0} dans le champ ADRESSE IP de l'écran CREER PARTIE et appuyer sur CONNEXION. S'il ne peut pas se connecter, faites Alt+Tab et autorisez l'accès dans le pare-feu Windows de cet ordinateur.", // French
        "In attesa del tuo amico. Deve inserire {0} nel campo INDIRIZZO IP della schermata CREA PARTITA e premere CONNETTI. Se non riesce a connettersi, usa Alt+Tab e consenti l'accesso nel Windows Firewall di questo computer.", // Italian
        "Esperando a tu amigo. Debe escribir {0} en el campo DIRECCIÓN IP de la pantalla CREAR PARTIDA y pulsar CONECTAR. Si no puede conectarse, usa Alt+Tab y permite el acceso en el Firewall de Windows de este ordenador.", // Spanish
        "Ожидание друга. Он должен ввести {0} в поле IP-АДРЕС на экране СОЗДАТЬ и нажать СОЕДИНЕНИЕ. Если подключиться не удаётся, нажмите Alt+Tab и разрешите доступ в брандмауэре Windows на этом компьютере.", // Russian
        "Oczekiwanie na znajomego. Musi wpisać {0} w polu ADRES IP na ekranie STWÓRZ GRĘ i nacisnąć PODŁĄCZ. Jeśli nie może się połączyć, przełącz się Alt+Tab i zezwól na dostęp w Zaporze systemu Windows na tym komputerze.", // Polish
        "Čeká se na tvého přítele. Musí zadat {0} do pole IP ADRESA na obrazovce VYTVOŘIT HRU a stisknout PŘIPOJIT. Pokud se nemůže připojit, přepni se pomocí Alt+Tab a povol přístup v bráně Windows Firewall na tomto počítači.", // Czech
        "Várakozás a barátodra. A JÁTÉK LÉTREHOZÁSA képernyőn az IP-CÍM mezőbe be kell írnia ezt: {0}, majd meg kell nyomnia a KAPCSOLÓDÁS gombot. Ha nem tud csatlakozni, Alt+Tab-bal engedélyezd a hozzáférést ennek a gépnek a Windows tűzfalában.", // Hungarian
        "フレンドを待っています。フレンドは「ゲーム作成」画面の「IPアドレス」欄に{0}と入力し、「接続」を押してください。接続できない場合は、Alt+Tabでこのコンピューターの Windows ファイアウォールのアクセスを許可してください。", // Japanese
    } },
    { "hint_wait_other", {
        "Waiting for another player. At least two players are needed.", // English
        "Diğer oyuncu bekleniyor. En az iki oyuncu gerekir.", // Turkish
        "Warte auf einen weiteren Spieler. Mindestens zwei Spieler werden benötigt.", // German
        "En attente d'un autre joueur. Il faut au moins deux joueurs.", // French
        "In attesa di un altro giocatore. Servono almeno due giocatori.", // Italian
        "Esperando a otro jugador. Se necesitan al menos dos jugadores.", // Spanish
        "Ожидание другого игрока. Нужно не менее двух игроков.", // Russian
        "Oczekiwanie na drugiego gracza. Potrzeba co najmniej dwóch graczy.", // Polish
        "Čeká se na dalšího hráče. Jsou potřeba alespoň dva hráči.", // Czech
        "Várakozás egy másik játékosra. Legalább két játékos szükséges.", // Hungarian
        "他のプレイヤーを待っています。2人以上のプレイヤーが必要です。", // Japanese
    } },
    { "hint_loading", {
        "A player is still loading, please wait.", // English
        "Oyunculardan biri henüz yükleniyor, lütfen bekle.", // Turkish
        "Ein Spieler lädt noch, bitte warten.", // German
        "Un joueur est encore en cours de chargement, veuillez patienter.", // French
        "Un giocatore sta ancora caricando, attendi.", // Italian
        "Un jugador todavía está cargando, espera.", // Spanish
        "Один из игроков ещё загружается, подождите.", // Russian
        "Jeden z graczy wciąż wczytuje grę, zaczekaj.", // Polish
        "Jeden z hráčů se ještě načítá, počkej prosím.", // Czech
        "Az egyik játékos még töltődik, kérlek, várj.", // Hungarian
        "ロード中のプレイヤーがいます。お待ちください。", // Japanese
    } },
    { "hint_press_ready", {
        "Press I'M READY when you are ready. The game starts by itself once everyone is ready.", // English
        "Hazır olduğunda HAZIRIM'a bas. Herkes hazır olunca oyun kendiliğinden başlar.", // Turkish
        "Drücke BEREIT, wenn du so weit bist. Das Spiel startet automatisch, sobald alle bereit sind.", // German
        "Appuyez sur JE SUIS PRÊT quand vous êtes prêt. La partie démarre d'elle-même quand tout le monde est prêt.", // French
        "Premi SONO PRONTO quando sei pronto. La partita inizia da sola quando tutti sono pronti.", // Italian
        "Pulsa ESTOY LISTO cuando estés listo. La partida empieza sola cuando todos están listos.", // Spanish
        "Нажмите Я ГОТОВ, когда будете готовы. Игра начнётся сама, когда все будут готовы.", // Russian
        "Naciśnij JESTEM GOTÓW, gdy będziesz gotów. Gra rozpocznie się sama, gdy wszyscy będą gotowi.", // Polish
        "Až budeš připraven, stiskni JSEM PŘIPRAVEN. Hra začne sama, jakmile budou všichni připraveni.", // Czech
        "Ha készen állsz, nyomd meg a KÉSZEN ÁLLOK gombot. A játék magától elindul, amikor mindenki készen áll.", // Hungarian
        "準備ができたら「準備完了」を押してください。全員の準備が完了するとゲームが自動的に始まります。", // Japanese
    } },
    { "hint_wait_ready", {
        "Waiting for the other players to press I'M READY. Press NOT READY if you change your mind.", // English
        "Diğer oyuncuların HAZIRIM demesi bekleniyor. Vazgeçersen HAZIR DEĞİLİM'e bas.", // Turkish
        "Warte darauf, dass die anderen Spieler BEREIT drücken. Drücke NICHT BEREIT, wenn du es dir anders überlegst.", // German
        "En attente des autres joueurs. Appuyez sur PAS PRÊT si vous changez d'avis.", // French
        "In attesa che gli altri giocatori premano SONO PRONTO. Premi NON PRONTO se cambi idea.", // Italian
        "Esperando a que los demás jugadores pulsen ESTOY LISTO. Pulsa NO ESTOY LISTO si cambias de opinión.", // Spanish
        "Ожидание, пока остальные игроки нажмут Я ГОТОВ. Если передумаете, нажмите НЕ ГОТОВ.", // Russian
        "Oczekiwanie, aż pozostali gracze nacisną JESTEM GOTÓW. Jeśli zmienisz zdanie, naciśnij NIE JESTEM GOTÓW.", // Polish
        "Čeká se, až ostatní hráči stisknou JSEM PŘIPRAVEN. Pokud si to rozmyslíš, stiskni NEJSEM PŘIPRAVEN.", // Czech
        "Várakozás, hogy a többi játékos megnyomja a KÉSZEN ÁLLOK gombot. Ha meggondolod magad, nyomd meg a NEM ÁLLOK KÉSZEN gombot.", // Hungarian
        "他のプレイヤーの準備完了を待っています。取り消す場合は「準備取消」を押してください。", // Japanese
    } },
    { "hint_leave", {
        "To leave the lobby, press BACK TO MENU on the left.", // English
        "Lobiden ayrılmak için soldaki MENÜYE DÖN'e bas.", // Turkish
        "Um die Lobby zu verlassen, drücke links ZURÜCK ZUM MENÜ.", // German
        "Pour quitter le salon, appuyez sur RETOUR AU MENU à gauche.", // French
        "Per uscire dalla lobby, premi TORNA AL MENU a sinistra.", // Italian
        "Para salir de la sala, pulsa VOLVER A MENÚ a la izquierda.", // Spanish
        "Чтобы выйти из лобби, нажмите НАЗАД слева.", // Russian
        "Aby opuścić lobby, naciśnij POWRÓT DO MENU po lewej.", // Polish
        "Lobby opustíš stisknutím ZPĚT DO MENU vlevo.", // Czech
        "A lobby elhagyásához nyomd meg bal oldalt a VISSZA A MENÜBE gombot.", // Hungarian
        "ロビーから出るには、左側の「メニューに戻る」を押してください。", // Japanese
    } },
    { "not_ported", {
        "This chapter has not been ported to co-op yet.", // English
        "Bu bölüm henüz co-op'a taşınmadı.", // Turkish
        "Dieses Kapitel wurde noch nicht für Koop umgesetzt.", // German
        "Ce chapitre n'a pas encore été adapté en coopération.", // French
        "Questo capitolo non è ancora stato adattato alla cooperativa.", // Italian
        "Este capítulo todavía no se ha adaptado al modo cooperativo.", // Spanish
        "Эта глава пока не перенесена в кооператив.", // Russian
        "Ten rozdział nie został jeszcze przeniesiony do trybu kooperacji.", // Polish
        "Tato kapitola zatím nebyla převedena do kooperace.", // Czech
        "Ez a fejezet még nem készült el kooperatív módban.", // Hungarian
        "このチャプターはまだCo-opに対応していません。", // Japanese
    } },
    { "unreachable", {
        "Could not reach the game. Check the address and make sure the host is waiting in the lobby. Windows Firewall may ask for permission on the host's computer; if you are on different networks, UDP port 64087 must be forwarded to it.", // English
        "Oyuna ulaşılamadı. Adresi kontrol et ve oyunu kuran oyuncunun lobide beklediğinden emin ol. Kuran bilgisayarda Windows Güvenlik Duvarı izin isteyebilir; farklı ağlardaysanız 64087 UDP bağlantı noktası ona yönlendirilmelidir.", // Turkish
        "Das Spiel ist nicht erreichbar. Prüfe die Adresse und ob der Host in der Lobby wartet. Auf dem Host-Computer fragt eventuell die Windows-Firewall nach einer Erlaubnis; in verschiedenen Netzwerken muss UDP-Port 64087 an ihn weitergeleitet werden.", // German
        "Impossible de joindre la partie. Vérifiez l'adresse et assurez-vous que l'hôte attend dans le salon. Le pare-feu Windows peut demander une autorisation sur l'ordinateur de l'hôte ; si vous êtes sur des réseaux différents, le port UDP 64087 doit lui être redirigé.", // French
        "Impossibile raggiungere la partita. Controlla l'indirizzo e assicurati che chi ospita sia in attesa nella lobby. Sul computer di chi ospita il Windows Firewall potrebbe chiedere un'autorizzazione; se siete su reti diverse, la porta UDP 64087 deve essere inoltrata a quel computer.", // Italian
        "No se pudo contactar con la partida. Comprueba la dirección y asegúrate de que el anfitrión espera en la sala. El Firewall de Windows puede pedir permiso en el ordenador del anfitrión; si estáis en redes distintas, hay que redirigirle el puerto UDP 64087.", // Spanish
        "Не удалось связаться с игрой. Проверьте адрес и убедитесь, что организатор ждёт в лобби. На компьютере организатора брандмауэр Windows может запросить разрешение; если вы в разных сетях, на него нужно перенаправить UDP-порт 64087.", // Russian
        "Nie udało się połączyć z grą. Sprawdź adres i upewnij się, że gospodarz czeka w lobby. Zapora systemu Windows na komputerze gospodarza może prosić o zgodę; jeśli jesteście w różnych sieciach, port UDP 64087 musi być na niego przekierowany.", // Polish
        "Hru se nepodařilo zastihnout. Zkontroluj adresu a ověř, že hostitel čeká v lobby. Na počítači hostitele může Windows Firewall žádat o povolení; pokud jste v různých sítích, musí na něj být přesměrován UDP port 64087.", // Czech
        "A játék nem érhető el. Ellenőrizd a címet, és győződj meg róla, hogy a gazda a lobbyban vár. A gazda gépén a Windows tűzfal engedélyt kérhet; ha különböző hálózaton vagytok, az UDP 64087-es portot át kell irányítani rá.", // Hungarian
        "ゲームに接続できませんでした。アドレスを確認し、ホストがロビーで待機していることを確認してください。ホストのPCでWindows ファイアウォールが許可を求めることがあります。別のネットワークにいる場合は、UDPポート64087をホストのPCに転送する必要があります。", // Japanese
    } },
    { "err_server_exe", {
        "The game could not be started. CrysisHeadlessServer.exe must be in the game's Bin64 folder.", // English
        "Oyun başlatılamadı. CrysisHeadlessServer.exe oyunun Bin64 klasöründe olmalı.", // Turkish
        "Das Spiel konnte nicht gestartet werden. CrysisHeadlessServer.exe muss im Bin64-Ordner des Spiels liegen.", // German
        "Impossible de lancer la partie. CrysisHeadlessServer.exe doit se trouver dans le dossier Bin64 du jeu.", // French
        "Impossibile avviare la partita. CrysisHeadlessServer.exe deve trovarsi nella cartella Bin64 del gioco.", // Italian
        "No se pudo iniciar la partida. CrysisHeadlessServer.exe debe estar en la carpeta Bin64 del juego.", // Spanish
        "Не удалось запустить игру. CrysisHeadlessServer.exe должен находиться в папке Bin64 игры.", // Russian
        "Nie udało się uruchomić gry. Plik CrysisHeadlessServer.exe musi znajdować się w folderze Bin64 gry.", // Polish
        "Hru se nepodařilo spustit. Soubor CrysisHeadlessServer.exe musí být ve složce Bin64 hry.", // Czech
        "A játékot nem sikerült elindítani. A CrysisHeadlessServer.exe fájlnak a játék Bin64 mappájában kell lennie.", // Hungarian
        "ゲームを開始できませんでした。CrysisHeadlessServer.exe はゲームのBin64フォルダーにある必要があります。", // Japanese
    } },
    { "err_server_prepare", {
        "The game server could not be set up. Details are in the game log.", // English
        "Oyun sunucusu hazırlanamadı. Ayrıntı oyun günlüğünde.", // Turkish
        "Der Spielserver konnte nicht eingerichtet werden. Details stehen im Spielprotokoll.", // German
        "Impossible de préparer le serveur de jeu. Détails dans le journal du jeu.", // French
        "Impossibile preparare il server di gioco. Dettagli nel registro del gioco.", // Italian
        "No se pudo preparar el servidor de juego. Hay detalles en el registro del juego.", // Spanish
        "Не удалось подготовить игровой сервер. Подробности в журнале игры.", // Russian
        "Nie udało się przygotować serwera gry. Szczegóły w dzienniku gry.", // Polish
        "Herní server se nepodařilo připravit. Podrobnosti jsou v herním protokolu.", // Czech
        "A játékszervert nem sikerült előkészíteni. A részletek a játék naplójában találhatók.", // Hungarian
        "ゲームサーバーを準備できませんでした。詳細はゲームのログを参照してください。", // Japanese
    } },
    { "err_server_start", {
        "The game server could not be started. Details are in the game log.", // English
        "Oyun sunucusu başlatılamadı. Ayrıntı oyun günlüğünde.", // Turkish
        "Der Spielserver konnte nicht gestartet werden. Details stehen im Spielprotokoll.", // German
        "Impossible de démarrer le serveur de jeu. Détails dans le journal du jeu.", // French
        "Impossibile avviare il server di gioco. Dettagli nel registro del gioco.", // Italian
        "No se pudo iniciar el servidor de juego. Hay detalles en el registro del juego.", // Spanish
        "Не удалось запустить игровой сервер. Подробности в журнале игры.", // Russian
        "Nie udało się uruchomić serwera gry. Szczegóły w dzienniku gry.", // Polish
        "Herní server se nepodařilo spustit. Podrobnosti jsou v herním protokolu.", // Czech
        "A játékszervert nem sikerült elindítani. A részletek a játék naplójában találhatók.", // Hungarian
        "ゲームサーバーを開始できませんでした。詳細はゲームのログを参照してください。", // Japanese
    } },
    { "preparing", {
        "PREPARING {0}, PLEASE WAIT...", // English
        "{0} HAZIRLANIYOR, LÜTFEN BEKLE...", // Turkish
        "{0} WIRD VORBEREITET, BITTE WARTEN...", // German
        "PRÉPARATION DE {0}, VEUILLEZ PATIENTER...", // French
        "PREPARAZIONE DI {0}, ATTENDI...", // Italian
        "PREPARANDO {0}, ESPERA...", // Spanish
        "ПОДГОТОВКА: {0}. ПОДОЖДИТЕ...", // Russian
        "PRZYGOTOWYWANIE: {0}. CZEKAJ...", // Polish
        "PŘÍPRAVA: {0}. ČEKEJ PROSÍM...", // Czech
        "{0} ELŐKÉSZÍTÉSE, KÉRLEK, VÁRJ...", // Hungarian
        "{0}を準備中です。お待ちください...", // Japanese
    } },
    { "err_server_stopped", {
        "The game stopped while being prepared. Details are in CoopServer.log in the game folder.", // English
        "Oyun hazırlanırken durdu. Ayrıntı oyun klasöründeki CoopServer.log dosyasında.", // Turkish
        "Das Spiel wurde während der Vorbereitung beendet. Details stehen in CoopServer.log im Spielordner.", // German
        "La partie s'est arrêtée pendant sa préparation. Détails dans CoopServer.log, dans le dossier du jeu.", // French
        "La partita si è interrotta durante la preparazione. Dettagli in CoopServer.log nella cartella del gioco.", // Italian
        "La partida se detuvo durante la preparación. Hay detalles en CoopServer.log, en la carpeta del juego.", // Spanish
        "Игра остановилась во время подготовки. Подробности в файле CoopServer.log в папке игры.", // Russian
        "Gra zatrzymała się podczas przygotowania. Szczegóły w pliku CoopServer.log w folderze gry.", // Polish
        "Hra se během přípravy zastavila. Podrobnosti jsou v souboru CoopServer.log ve složce hry.", // Czech
        "A játék előkészítés közben leállt. A részletek a játék mappájában lévő CoopServer.log fájlban találhatók.", // Hungarian
        "準備中にゲームが停止しました。詳細はゲームフォルダーのCoopServer.logを参照してください。", // Japanese
    } },
    { "err_server_timeout", {
        "The game was not ready in time. Details are in CoopServer.log in the game folder.", // English
        "Oyun zamanında hazırlanamadı. Ayrıntı oyun klasöründeki CoopServer.log dosyasında.", // Turkish
        "Das Spiel wurde nicht rechtzeitig fertig. Details stehen in CoopServer.log im Spielordner.", // German
        "La partie n'a pas été prête à temps. Détails dans CoopServer.log, dans le dossier du jeu.", // French
        "La partita non è stata pronta in tempo. Dettagli in CoopServer.log nella cartella del gioco.", // Italian
        "La partida no estuvo lista a tiempo. Hay detalles en CoopServer.log, en la carpeta del juego.", // Spanish
        "Игра не подготовилась вовремя. Подробности в файле CoopServer.log в папке игры.", // Russian
        "Gra nie została przygotowana na czas. Szczegóły w pliku CoopServer.log w folderze gry.", // Polish
        "Hra nebyla připravena včas. Podrobnosti jsou v souboru CoopServer.log ve složce hry.", // Czech
        "A játék nem készült el időben. A részletek a játék mappájában lévő CoopServer.log fájlban találhatók.", // Hungarian
        "ゲームの準備が時間内に完了しませんでした。詳細はゲームフォルダーのCoopServer.logを参照してください。", // Japanese
    } },
    { "campaign_complete", {
        "Campaign complete.", // English
        "Kampanya tamamlandı.", // Turkish
        "Kampagne abgeschlossen.", // German
        "Campagne terminée.", // French
        "Campagna completata.", // Italian
        "Campaña completada.", // Spanish
        "Кампания пройдена.", // Russian
        "Kampania ukończona.", // Polish
        "Kampaň dokončena.", // Czech
        "A hadjárat véget ért.", // Hungarian
        "キャンペーン完了。", // Japanese
    } },
    { "level_complete", {
        "Chapter complete. The next chapter has not been ported to co-op yet.", // English
        "Bölüm tamamlandı. Sonraki bölüm henüz co-op'a taşınmadı.", // Turkish
        "Kapitel abgeschlossen. Das nächste Kapitel wurde noch nicht für Koop umgesetzt.", // German
        "Chapitre terminé. Le chapitre suivant n'a pas encore été adapté en coopération.", // French
        "Capitolo completato. Il capitolo successivo non è ancora stato adattato alla cooperativa.", // Italian
        "Capítulo completado. El siguiente capítulo todavía no se ha adaptado al modo cooperativo.", // Spanish
        "Глава пройдена. Следующая глава пока не перенесена в кооператив.", // Russian
        "Rozdział ukończony. Następny rozdział nie został jeszcze przeniesiony do trybu kooperacji.", // Polish
        "Kapitola dokončena. Další kapitola zatím nebyla převedena do kooperace.", // Czech
        "A fejezet véget ért. A következő fejezet még nem készült el kooperatív módban.", // Hungarian
        "チャプター完了。次のチャプターはまだCo-opに対応していません。", // Japanese
    } },
    { "friendly_fire", {
        "FRIENDLY FIRE", // English
        "DOST ATEŞİ", // Turkish
        "TEAMBESCHUSS", // German
        "TIR AMI", // French
        "FUOCO AMICO", // Italian
        "FUEGO AMIGO", // Spanish
        "УРОН СВОИМ", // Russian
        "WŁASNY OSTRZAŁ", // Polish
        "STŘELBA SPOJENCŮ", // Czech
        "BARÁTI TŰZ", // Hungarian
        "フレンドリファイア", // Japanese
    } },
    { "diff_1", {
        "EASY", // English
        "KOLAY", // Turkish
        "LEICHT", // German
        "FACILE", // French
        "FACILE", // Italian
        "FÁCIL", // Spanish
        "КУРСАНТ", // Russian
        "NISKI", // Polish
        "LEHKÁ", // Czech
        "KÖNNYŰ", // Hungarian
        "EASY", // Japanese
    } },
    { "diff_2", {
        "NORMAL", // English
        "NORMAL", // Turkish
        "NORMAL", // German
        "NORMAL", // French
        "NORMALE", // Italian
        "NORMAL", // Spanish
        "РЯДОВОЙ", // Russian
        "NORMALNY", // Polish
        "NORMÁLNÍ", // Czech
        "NORMÁL", // Hungarian
        "NORMAL", // Japanese
    } },
    { "diff_3", {
        "HARD", // English
        "GERÇEKÇİ", // Turkish
        "SCHWER", // German
        "DIFFICILE", // French
        "REALISTICO", // Italian
        "REALISTA", // Spanish
        "ОФИЦЕР", // Russian
        "WYSOKI", // Polish
        "REALISTICKÁ", // Czech
        "REALISZTIKUS", // Hungarian
        "REALISTIC", // Japanese
    } },
    { "diff_4", {
        "DELTA", // English
        "DELTA", // Turkish
        "DELTA", // German
        "DELTA", // French
        "DELTA", // Italian
        "DELTA", // Spanish
        "СПЕЦНАЗ", // Russian
        "DELTA", // Polish
        "DELTA", // Czech
        "DELTA", // Hungarian
        "DELTA", // Japanese
    } },
    { "btn_connect", {
        "CONNECT", // English
        "BAĞLAN", // Turkish
        "VERBINDEN", // German
        "CONNEXION", // French
        "CONNETTI", // Italian
        "CONECTAR", // Spanish
        "СОЕДИНЕНИЕ", // Russian
        "PODŁĄCZ", // Polish
        "PŘIPOJIT", // Czech
        "KAPCSOLÓDÁS", // Hungarian
        "接続", // Japanese
    } },
    { "join_title", {
        "JOIN GAME", // English
        "OYUNA KATIL", // Turkish
        "SPIEL BEITRETEN", // German
        "REJOINDRE", // French
        "ENTRA", // Italian
        "UNIRSE A PARTIDA", // Spanish
        "ПРИСОЕДИНИТЬСЯ", // Russian
        "DOŁĄCZ DO GRY", // Polish
        "PŘIPOJIT KE HŘE", // Czech
        "CSATLAKOZÁS", // Hungarian
        "ゲームに参加", // Japanese
    } },
    { "chapter_Contact", {
        "CONTACT", // English
        "TEMAS", // Turkish
        "KONTAKT", // German
        "CONTACT", // French
        "CONTATTO", // Italian
        "CONTACTO", // Spanish
        "КОНТАКТ", // Russian
        "KONTAKT", // Polish
        "KONTAKT", // Czech
        "KAPCSOLATFELVÉTEL", // Hungarian
        "接触", // Japanese
    } },
    { "chapter_Recovery", {
        "RECOVERY", // English
        "KURTARMA", // Turkish
        "BERGUNG", // German
        "RÉCUPÉRATION", // French
        "RECUPERO", // Italian
        "RECUPERACIÓN", // Spanish
        "СПАСЕНИЕ", // Russian
        "ODZYSKANIE", // Polish
        "ZÁCHRANA", // Czech
        "MENTÉS", // Hungarian
        "救出", // Japanese
    } },
    { "chapter_Relic", {
        "RELIC", // English
        "KALINTI", // Turkish
        "RELIKT", // German
        "RELIQUE", // French
        "RELIQUIA", // Italian
        "RELIQUIA", // Spanish
        "РЕЛИКВИЯ", // Russian
        "RELIKWIA", // Polish
        "RELIKVIE", // Czech
        "EREKLYE", // Hungarian
        "遺物", // Japanese
    } },
    { "chapter_Assault", {
        "ASSAULT", // English
        "SALDIRI", // Turkish
        "ANGRIFF", // German
        "ASSAUT", // French
        "ASSALTO", // Italian
        "ASALTO", // Spanish
        "ШТУРМ", // Russian
        "SZTURM", // Polish
        "ÚTOK", // Czech
        "ROHAM", // Hungarian
        "強襲", // Japanese
    } },
    { "chapter_Onslaught", {
        "ONSLAUGHT", // English
        "HÜCUM", // Turkish
        "ANSTURM", // German
        "OFFENSIVE", // French
        "OFFENSIVA", // Italian
        "EMBESTIDA", // Spanish
        "НАТИСК", // Russian
        "NATARCIE", // Polish
        "NÁPOR", // Czech
        "ÁTTÖRÉS", // Hungarian
        "猛攻", // Japanese
    } },
    { "chapter_Awakening", {
        "AWAKENING", // English
        "UYANIŞ", // Turkish
        "ERWACHEN", // German
        "ÉVEIL", // French
        "RISVEGLIO", // Italian
        "DESPERTAR", // Spanish
        "ПРОБУЖДЕНИЕ", // Russian
        "PRZEBUDZENIE", // Polish
        "PROBUZENÍ", // Czech
        "ÉBREDÉS", // Hungarian
        "覚醒", // Japanese
    } },
    { "chapter_Core", {
        "CORE", // English
        "ÇEKİRDEK", // Turkish
        "KERN", // German
        "NOYAU", // French
        "NUCLEO", // Italian
        "NÚCLEO", // Spanish
        "ЯДРО", // Russian
        "RDZEŃ", // Polish
        "JÁDRO", // Czech
        "MAG", // Hungarian
        "コア", // Japanese
    } },
    { "chapter_Paradise", {
        "PARADISE LOST", // English
        "KAYIP CENNET", // Turkish
        "VERLORENES PARADIES", // German
        "PARADIS PERDU", // French
        "PARADISO PERDUTO", // Italian
        "PARAÍSO PERDIDO", // Spanish
        "ПОТЕРЯННЫЙ РАЙ", // Russian
        "RAJ UTRACONY", // Polish
        "ZTRACENÝ RÁJ", // Czech
        "ELVESZETT PARADICSOM", // Hungarian
        "失楽園", // Japanese
    } },
    { "chapter_Exodus", {
        "EXODUS", // English
        "GÖÇ", // Turkish
        "EXODUS", // German
        "EXODE", // French
        "ESODO", // Italian
        "ÉXODO", // Spanish
        "ИСХОД", // Russian
        "EXODUS", // Polish
        "EXODUS", // Czech
        "EXODUS", // Hungarian
        "脱出", // Japanese
    } },
    { "chapter_Ascension", {
        "ASCENSION", // English
        "YÜKSELİŞ", // Turkish
        "AUFSTIEG", // German
        "ASCENSION", // French
        "ASCENSIONE", // Italian
        "ASCENSIÓN", // Spanish
        "ВОЗНЕСЕНИЕ", // Russian
        "WZNIESIENIE", // Polish
        "VZESTUP", // Czech
        "FELEMELKEDÉS", // Hungarian
        "上昇", // Japanese
    } },
    { "chapter_Reckoning", {
        "RECKONING", // English
        "HESAPLAŞMA", // Turkish
        "ABRECHNUNG", // German
        "JUGEMENT", // French
        "RESA DEI CONTI", // Italian
        "AJUSTE DE CUENTAS", // Spanish
        "РАСПЛАТА", // Russian
        "ROZRACHUNEK", // Polish
        "ZÚČTOVÁNÍ", // Czech
        "LESZÁMOLÁS", // Hungarian
        "決着", // Japanese
    } },
    { "desc_Contact", {
        "The first chapter of the campaign: the jump from the plane, the landing on the island and regrouping with the team. The game starts when everyone in the lobby has pressed I'M READY.", // English
        "Kampanyanın ilk bölümü: uçaktan atlayış, adaya iniş ve takımla buluşma. Oyun, lobideki herkes HAZIRIM deyince başlar.", // Turkish
        "Das erste Kapitel der Kampagne: Absprung aus dem Flugzeug, Landung auf der Insel und Sammeln des Teams. Das Spiel beginnt, sobald alle in der Lobby BEREIT gedrückt haben.", // German
        "Premier chapitre de la campagne : saut depuis l'avion, atterrissage sur l'île et regroupement avec l'équipe. La partie commence quand tout le monde dans le salon a appuyé sur JE SUIS PRÊT.", // French
        "Primo capitolo della campagna: lancio dall'aereo, atterraggio sull'isola e ricongiungimento con la squadra. La partita inizia quando tutti nella lobby hanno premuto SONO PRONTO.", // Italian
        "Primer capítulo de la campaña: salto desde el avión, aterrizaje en la isla y reunión con el equipo. La partida empieza cuando todos en la sala pulsan ESTOY LISTO.", // Spanish
        "Первая глава кампании: прыжок с самолёта, высадка на остров и встреча с командой. Игра начнётся, когда все в лобби нажмут Я ГОТОВ.", // Russian
        "Pierwszy rozdział kampanii: skok z samolotu, lądowanie na wyspie i spotkanie z drużyną. Gra rozpocznie się, gdy wszyscy w lobby nacisną JESTEM GOTÓW.", // Polish
        "První kapitola kampaně: seskok z letadla, přistání na ostrově a setkání s týmem. Hra začne, jakmile všichni v lobby stisknou JSEM PŘIPRAVEN.", // Czech
        "A hadjárat első fejezete: ugrás a repülőből, landolás a szigeten és találkozás a csapattal. A játék akkor indul, amikor a lobbyban mindenki megnyomta a KÉSZEN ÁLLOK gombot.", // Hungarian
        "キャンペーン最初のチャプター：輸送機からの降下、島への着地、チームとの合流。ロビーの全員が「準備完了」を押すとゲームが始まります。", // Japanese
    } },
    { "desc_Recovery", {
        "The second chapter of the campaign: infiltrate the village and find the hostages. The team starts with the weapons it carried from CONTACT or with the chapter's equipment.", // English
        "Kampanyanın ikinci bölümü: köye sız ve rehineleri bul. Takım, TEMAS bölümünden taşıdığı silahlarla ya da bölümün donanımıyla başlar.", // Turkish
        "Das zweite Kapitel der Kampagne: Schleiche dich ins Dorf und finde die Geiseln. Das Team startet mit den Waffen aus KONTAKT oder mit der Ausrüstung des Kapitels.", // German
        "Deuxième chapitre de la campagne : infiltrez le village et retrouvez les otages. L'équipe commence avec les armes rapportées du chapitre CONTACT ou avec l'équipement du chapitre.", // French
        "Secondo capitolo della campagna: infiltrati nel villaggio e trova gli ostaggi. La squadra inizia con le armi portate da CONTATTO o con l'equipaggiamento del capitolo.", // Italian
        "Segundo capítulo de la campaña: infíltrate en la aldea y encuentra a los rehenes. El equipo empieza con las armas traídas de CONTACTO o con el equipamiento del capítulo.", // Spanish
        "Вторая глава кампании: проникните в деревню и найдите заложников. Команда начинает с оружием из главы «КОНТАКТ» или со снаряжением главы.", // Russian
        "Drugi rozdział kampanii: przeniknij do wioski i odnajdź zakładników. Drużyna zaczyna z bronią z rozdziału KONTAKT lub z wyposażeniem rozdziału.", // Polish
        "Druhá kapitola kampaně: pronikni do vesnice a najdi rukojmí. Tým začíná se zbraněmi z kapitoly KONTAKT nebo s výbavou kapitoly.", // Czech
        "A hadjárat második fejezete: juss be a faluba, és találd meg a túszokat. A csapat a(z) KAPCSOLATFELVÉTEL fejezetből hozott fegyverekkel vagy a fejezet felszerelésével indul.", // Hungarian
        "キャンペーン第2チャプター：村に潜入し、人質を見つけ出せ。 チームは「接触」から持ち越した武器か、チャプターの装備で開始します。", // Japanese
    } },
    { "desc_Relic", {
        "The third chapter of the campaign: advance to the archaeological dig site. The team starts with the weapons it carried from RECOVERY or with the chapter's equipment.", // English
        "Kampanyanın üçüncü bölümü: arkeolojik kazı alanına ilerle. Takım, KURTARMA bölümünden taşıdığı silahlarla ya da bölümün donanımıyla başlar.", // Turkish
        "Das dritte Kapitel der Kampagne: Rücke zur archäologischen Ausgrabungsstätte vor. Das Team startet mit den Waffen aus BERGUNG oder mit der Ausrüstung des Kapitels.", // German
        "Troisième chapitre de la campagne : progressez jusqu'au site de fouilles archéologiques. L'équipe commence avec les armes rapportées du chapitre RÉCUPÉRATION ou avec l'équipement du chapitre.", // French
        "Terzo capitolo della campagna: avanza fino al sito di scavi archeologici. La squadra inizia con le armi portate da RECUPERO o con l'equipaggiamento del capitolo.", // Italian
        "Tercer capítulo de la campaña: avanza hasta la excavación arqueológica. El equipo empieza con las armas traídas de RECUPERACIÓN o con el equipamiento del capítulo.", // Spanish
        "Третья глава кампании: доберитесь до места археологических раскопок. Команда начинает с оружием из главы «СПАСЕНИЕ» или со снаряжением главы.", // Russian
        "Trzeci rozdział kampanii: dotrzyj do stanowiska wykopalisk archeologicznych. Drużyna zaczyna z bronią z rozdziału ODZYSKANIE lub z wyposażeniem rozdziału.", // Polish
        "Třetí kapitola kampaně: postupuj k archeologickému nalezišti. Tým začíná se zbraněmi z kapitoly ZÁCHRANA nebo s výbavou kapitoly.", // Czech
        "A hadjárat harmadik fejezete: haladj előre a régészeti ásatásig. A csapat a(z) MENTÉS fejezetből hozott fegyverekkel vagy a fejezet felszerelésével indul.", // Hungarian
        "キャンペーン第3チャプター：考古学発掘現場へ進め。 チームは「救出」から持ち越した武器か、チャプターの装備で開始します。", // Japanese
    } },
    { "desc_Assault", {
        "The fourth chapter of the campaign: land at the harbor and silence the anti-aircraft guns. The team starts with the weapons it carried from RELIC or with the chapter's equipment.", // English
        "Kampanyanın dördüncü bölümü: limana çıkarma yap ve uçaksavarları sustur. Takım, KALINTI bölümünden taşıdığı silahlarla ya da bölümün donanımıyla başlar.", // Turkish
        "Das vierte Kapitel der Kampagne: Lande im Hafen und schalte die Flugabwehr aus. Das Team startet mit den Waffen aus RELIKT oder mit der Ausrüstung des Kapitels.", // German
        "Quatrième chapitre de la campagne : débarquez au port et réduisez les défenses antiaériennes au silence. L'équipe commence avec les armes rapportées du chapitre RELIQUE ou avec l'équipement du chapitre.", // French
        "Quarto capitolo della campagna: sbarca al porto e neutralizza la contraerea. La squadra inizia con le armi portate da RELIQUIA o con l'equipaggiamento del capitolo.", // Italian
        "Cuarto capítulo de la campaña: desembarca en el puerto y silencia las defensas antiaéreas. El equipo empieza con las armas traídas de RELIQUIA o con el equipamiento del capítulo.", // Spanish
        "Четвёртая глава кампании: высадитесь в порту и подавите зенитные орудия. Команда начинает с оружием из главы «РЕЛИКВИЯ» или со снаряжением главы.", // Russian
        "Czwarty rozdział kampanii: wyląduj w porcie i unieszkodliw obronę przeciwlotniczą. Drużyna zaczyna z bronią z rozdziału RELIKWIA lub z wyposażeniem rozdziału.", // Polish
        "Čtvrtá kapitola kampaně: vylodi se v přístavu a umlč protiletadlová děla. Tým začíná se zbraněmi z kapitoly RELIKVIE nebo s výbavou kapitoly.", // Czech
        "A hadjárat negyedik fejezete: szállj partra a kikötőben, és hallgattasd el a légvédelmi ágyúkat. A csapat a(z) EREKLYE fejezetből hozott fegyverekkel vagy a fejezet felszerelésével indul.", // Hungarian
        "キャンペーン第4チャプター：港に上陸し、対空砲を沈黙させろ。 チームは「遺物」から持ち越した武器か、チャプターの装備で開始します。", // Japanese
    } },
    { "desc_Onslaught", {
        "The fifth chapter of the campaign: cross the valley with the tank column and push on to the mine. Two players share a tank; four players start with two tanks. The team keeps the weapons it carried from ASSAULT.", // English
        "Kampanyanın beşinci bölümü: tank birliğiyle vadiyi geç ve madene ilerle. İki oyuncu bir tankı paylaşır; dört oyuncu iki tankla başlar. Takım, SALDIRI bölümünden taşıdığı silahları korur.", // Turkish
        "Das fünfte Kapitel der Kampagne: Durchquere mit der Panzerkolonne das Tal und rücke zur Mine vor. Zwei Spieler teilen sich einen Panzer; vier Spieler starten mit zwei Panzern. Das Team behält die Waffen aus ANGRIFF.", // German
        "Cinquième chapitre de la campagne : traversez la vallée avec la colonne de chars et avancez jusqu'à la mine. Deux joueurs partagent un char ; quatre joueurs commencent avec deux chars. L'équipe garde les armes rapportées du chapitre ASSAUT.", // French
        "Quinto capitolo della campagna: attraversa la valle con la colonna di carri armati e avanza fino alla miniera. Due giocatori condividono un carro; quattro giocatori partono con due carri. La squadra mantiene le armi portate da ASSALTO.", // Italian
        "Quinto capítulo de la campaña: cruza el valle con la columna de tanques y avanza hasta la mina. Dos jugadores comparten un tanque; cuatro jugadores empiezan con dos tanques. El equipo conserva las armas traídas de ASALTO.", // Spanish
        "Пятая глава кампании: пройдите долину с танковой колонной и пробейтесь к шахте. Два игрока делят один танк; четыре игрока начинают с двумя танками. Команда сохраняет оружие из главы «ШТУРМ».", // Russian
        "Piąty rozdział kampanii: przejedź dolinę z kolumną czołgów i przebij się do kopalni. Dwóch graczy dzieli jeden czołg; czterech graczy zaczyna z dwoma czołgami. Drużyna zachowuje broń z rozdziału SZTURM.", // Polish
        "Pátá kapitola kampaně: projeď s tankovou kolonou údolím a probij se k dolu. Dva hráči sdílejí jeden tank; čtyři hráči začínají se dvěma tanky. Tým si ponechává zbraně z kapitoly ÚTOK.", // Czech
        "A hadjárat ötödik fejezete: kelj át a völgyön a harckocsioszloppal, és nyomulj előre a bányáig. Két játékos egy harckocsin osztozik; négy játékos két harckocsival indul. A csapat megtartja a ROHAM fejezetből hozott fegyvereket.", // Hungarian
        "キャンペーン第5チャプター：戦車部隊と共に谷を越え、鉱山へ進め。2人のプレイヤーで1台の戦車に乗り、4人なら2台の戦車で開始します。チームは「強襲」から持ち越した武器を保持します。", // Japanese
    } },
    { "desc_Awakening", {
        "The sixth chapter of the campaign: enter the mine and go after Kyong. The team starts with the weapons it carried from ONSLAUGHT or with the chapter's equipment.", // English
        "Kampanyanın altıncı bölümü: madene gir ve Kyong'un peşine düş. Takım, HÜCUM bölümünden taşıdığı silahlarla ya da bölümün donanımıyla başlar.", // Turkish
        "Das sechste Kapitel der Kampagne: Dringe in die Mine ein und verfolge Kyong. Das Team startet mit den Waffen aus ANSTURM oder mit der Ausrüstung des Kapitels.", // German
        "Sixième chapitre de la campagne : entrez dans la mine et lancez-vous à la poursuite de Kyong. L'équipe commence avec les armes rapportées du chapitre OFFENSIVE ou avec l'équipement du chapitre.", // French
        "Sesto capitolo della campagna: entra nella miniera e mettiti sulle tracce di Kyong. La squadra inizia con le armi portate da OFFENSIVA o con l'equipaggiamento del capitolo.", // Italian
        "Sexto capítulo de la campaña: entra en la mina y ve tras Kyong. El equipo empieza con las armas traídas de EMBESTIDA o con el equipamiento del capítulo.", // Spanish
        "Шестая глава кампании: спуститесь в шахту и начните погоню за Кёном. Команда начинает с оружием из главы «НАТИСК» или со снаряжением главы.", // Russian
        "Szósty rozdział kampanii: wejdź do kopalni i rusz w pościg za Kyongiem. Drużyna zaczyna z bronią z rozdziału NATARCIE lub z wyposażeniem rozdziału.", // Polish
        "Šestá kapitola kampaně: vstup do dolu a pronásleduj Kyonga. Tým začíná se zbraněmi z kapitoly NÁPOR nebo s výbavou kapitoly.", // Czech
        "A hadjárat hatodik fejezete: menj be a bányába, és eredj Kyong nyomába. A csapat a(z) ÁTTÖRÉS fejezetből hozott fegyverekkel vagy a fejezet felszerelésével indul.", // Hungarian
        "キャンペーン第6チャプター：鉱山に入り、キョンを追え。 チームは「猛攻」から持ち越した武器か、チャプターの装備で開始します。", // Japanese
    } },
    { "desc_Core", {
        "The seventh chapter of the campaign: get inside the alien ship and reach the core. The team starts with the weapons it carried from AWAKENING or with the chapter's equipment.", // English
        "Kampanyanın yedinci bölümü: yabancı geminin içine gir ve çekirdeğe ulaş. Takım, UYANIŞ bölümünden taşıdığı silahlarla ya da bölümün donanımıyla başlar.", // Turkish
        "Das siebte Kapitel der Kampagne: Dringe in das Alien-Schiff ein und erreiche den Kern. Das Team startet mit den Waffen aus ERWACHEN oder mit der Ausrüstung des Kapitels.", // German
        "Septième chapitre de la campagne : pénétrez dans le vaisseau extraterrestre et atteignez le noyau. L'équipe commence avec les armes rapportées du chapitre ÉVEIL ou avec l'équipement du chapitre.", // French
        "Settimo capitolo della campagna: entra nella nave aliena e raggiungi il nucleo. La squadra inizia con le armi portate da RISVEGLIO o con l'equipaggiamento del capitolo.", // Italian
        "Séptimo capítulo de la campaña: entra en la nave alienígena y alcanza el núcleo. El equipo empieza con las armas traídas de DESPERTAR o con el equipamiento del capítulo.", // Spanish
        "Седьмая глава кампании: проникните в корабль пришельцев и доберитесь до ядра. Команда начинает с оружием из главы «ПРОБУЖДЕНИЕ» или со снаряжением главы.", // Russian
        "Siódmy rozdział kampanii: dostań się do statku obcych i dotrzyj do rdzenia. Drużyna zaczyna z bronią z rozdziału PRZEBUDZENIE lub z wyposażeniem rozdziału.", // Polish
        "Sedmá kapitola kampaně: pronikni do mimozemské lodi a dostaň se k jádru. Tým začíná se zbraněmi z kapitoly PROBUZENÍ nebo s výbavou kapitoly.", // Czech
        "A hadjárat hetedik fejezete: hatolj be az idegen hajóba, és juss el a magig. A csapat a(z) ÉBREDÉS fejezetből hozott fegyverekkel vagy a fejezet felszerelésével indul.", // Hungarian
        "キャンペーン第7チャプター：異星船に侵入し、コアに到達せよ。 チームは「覚醒」から持ち越した武器か、チャプターの装備で開始します。", // Japanese
    } },
    { "desc_Paradise", {
        "The eighth chapter of the campaign: find Prophet on the frozen island and help him get out of the sphere. The team starts with the weapons it carried from CORE or with the chapter's equipment.", // English
        "Kampanyanın sekizinci bölümü: donmuş adada Prophet’i bul ve küreden çıkmasına yardım et. Takım, ÇEKİRDEK bölümünden taşıdığı silahlarla ya da bölümün donanımıyla başlar.", // Turkish
        "Das achte Kapitel der Kampagne: Finde Prophet auf der gefrorenen Insel und hilf ihm aus der Sphäre. Das Team startet mit den Waffen aus KERN oder mit der Ausrüstung des Kapitels.", // German
        "Huitième chapitre de la campagne : retrouvez Prophet sur l'île gelée et aidez-le à sortir de la sphère. L'équipe commence avec les armes rapportées du chapitre NOYAU ou avec l'équipement du chapitre.", // French
        "Ottavo capitolo della campagna: trova Prophet sull'isola ghiacciata e aiutalo a uscire dalla sfera. La squadra inizia con le armi portate da NUCLEO o con l'equipaggiamento del capitolo.", // Italian
        "Octavo capítulo de la campaña: encuentra a Prophet en la isla helada y ayúdale a salir de la esfera. El equipo empieza con las armas traídas de NÚCLEO o con el equipamiento del capítulo.", // Spanish
        "Восьмая глава кампании: найдите Пророка на замёрзшем острове и помогите ему выбраться из сферы. Команда начинает с оружием из главы «ЯДРО» или со снаряжением главы.", // Russian
        "Ósmy rozdział kampanii: odnajdź Proroka na zamarzniętej wyspie i pomóż mu wydostać się ze sfery. Drużyna zaczyna z bronią z rozdziału RDZEŃ lub z wyposażeniem rozdziału.", // Polish
        "Osmá kapitola kampaně: najdi Propheta na zamrzlém ostrově a pomoz mu dostat se ze sféry. Tým začíná se zbraněmi z kapitoly JÁDRO nebo s výbavou kapitoly.", // Czech
        "A hadjárat nyolcadik fejezete: találd meg Prophetet a befagyott szigeten, és segíts neki kijutni a gömbből. A csapat a(z) MAG fejezetből hozott fegyverekkel vagy a fejezet felszerelésével indul.", // Hungarian
        "キャンペーン第8チャプター：凍りついた島でプロフェットを見つけ、球体からの脱出を助けろ。 チームは「コア」から持ち越した武器か、チャプターの装備で開始します。", // Japanese
    } },
    { "desc_Exodus", {
        "The ninth chapter of the campaign: cross the frozen valley and reach the evacuation point with Prophet, who escaped the sphere. The team starts with the weapons it carried from PARADISE LOST or with the chapter's equipment.", // English
        "Kampanyanın dokuzuncu bölümü: donmuş vadiden geçip küreden kaçan Prophet'le birlikte tahliye noktasına ulaş. Takım, KAYIP CENNET bölümünden taşıdığı silahlarla ya da bölümün donanımıyla başlar.", // Turkish
        "Das neunte Kapitel der Kampagne: Durchquere das gefrorene Tal und erreiche mit Prophet, der aus der Sphäre entkommen ist, den Evakuierungspunkt. Das Team startet mit den Waffen aus VERLORENES PARADIES oder mit der Ausrüstung des Kapitels.", // German
        "Neuvième chapitre de la campagne : traversez la vallée gelée et rejoignez le point d'évacuation avec Prophet, échappé de la sphère. L'équipe commence avec les armes rapportées du chapitre PARADIS PERDU ou avec l'équipement du chapitre.", // French
        "Nono capitolo della campagna: attraversa la valle ghiacciata e raggiungi il punto di evacuazione insieme a Prophet, fuggito dalla sfera. La squadra inizia con le armi portate da PARADISO PERDUTO o con l'equipaggiamento del capitolo.", // Italian
        "Noveno capítulo de la campaña: cruza el valle helado y llega al punto de evacuación con Prophet, que ha escapado de la esfera. El equipo empieza con las armas traídas de PARAÍSO PERDIDO o con el equipamiento del capítulo.", // Spanish
        "Девятая глава кампании: пересеките замёрзшую долину и вместе с Пророком, сбежавшим из сферы, доберитесь до точки эвакуации. Команда начинает с оружием из главы «ПОТЕРЯННЫЙ РАЙ» или со снаряжением главы.", // Russian
        "Dziewiąty rozdział kampanii: przejdź przez zamarzniętą dolinę i dotrzyj do punktu ewakuacji z Prorokiem, który uciekł ze sfery. Drużyna zaczyna z bronią z rozdziału RAJ UTRACONY lub z wyposażeniem rozdziału.", // Polish
        "Devátá kapitola kampaně: projdi zamrzlým údolím a dostaň se s Prophetem, který unikl ze sféry, k evakuačnímu bodu. Tým začíná se zbraněmi z kapitoly ZTRACENÝ RÁJ nebo s výbavou kapitoly.", // Czech
        "A hadjárat kilencedik fejezete: kelj át a befagyott völgyön, és juss el a gömbből megszökött Prophettel az evakuációs pontig. A csapat a(z) ELVESZETT PARADICSOM fejezetből hozott fegyverekkel vagy a fejezet felszerelésével indul.", // Hungarian
        "キャンペーン第9チャプター：凍った谷を越え、球体から脱出したプロフェットと共に避難地点へ向かえ。 チームは「失楽園」から持ち越した武器か、チャプターの装備で開始します。", // Japanese
    } },
    { "desc_Ascension", {
        "The tenth chapter of the campaign: every player flies their own VTOL. Escape the sphere, protect the evacuating troops and leave the island.", // English
        "Kampanyanın onuncu bölümü: her oyuncu kendi VTOL’unu kullanır. Küreden kaç, tahliye birliklerini koru ve adadan ayrıl.", // Turkish
        "Das zehnte Kapitel der Kampagne: Jeder Spieler fliegt seinen eigenen VTOL. Entkomme der Sphäre, schütze die Evakuierungstruppen und verlasse die Insel.", // German
        "Dixième chapitre de la campagne : chaque joueur pilote son propre VTOL. Échappez à la sphère, protégez les troupes d'évacuation et quittez l'île.", // French
        "Decimo capitolo della campagna: ogni giocatore pilota il proprio VTOL. Fuggi dalla sfera, proteggi le truppe in evacuazione e lascia l'isola.", // Italian
        "Décimo capítulo de la campaña: cada jugador pilota su propio VTOL. Escapa de la esfera, protege a las tropas de evacuación y abandona la isla.", // Spanish
        "Десятая глава кампании: каждый игрок управляет своим VTOL. Вырвитесь из сферы, прикройте эвакуацию и покиньте остров.", // Russian
        "Dziesiąty rozdział kampanii: każdy gracz pilotuje własny VTOL. Uciekaj ze sfery, osłaniaj ewakuację i opuść wyspę.", // Polish
        "Desátá kapitola kampaně: každý hráč pilotuje vlastní VTOL. Unikni ze sféry, chraň evakuační jednotky a opusť ostrov.", // Czech
        "A hadjárat tizedik fejezete: minden játékos a saját VTOL-ját vezeti. Menekülj el a gömbtől, védd az evakuáló csapatokat, és hagyd el a szigetet.", // Hungarian
        "キャンペーン第10チャプター：各プレイヤーが自分のVTOLを操縦する。球体から脱出し、撤退部隊を守り、島を離れろ。", // Japanese
    } },
    { "desc_Reckoning", {
        "The final chapter of the campaign: wake up on the aircraft carrier, defend the fleet under attack and settle the score with the giant alien ship. The team starts with the chapter's equipment.", // English
        "Kampanyanın son bölümü: uçak gemisinde uyan, saldırıya uğrayan donanmayı savun ve dev uzaylı gemisiyle hesaplaş. Takım, bölümün donanımıyla başlar.", // Turkish
        "Das letzte Kapitel der Kampagne: Erwache auf dem Flugzeugträger, verteidige die angegriffene Flotte und rechne mit dem riesigen Alien-Schiff ab. Das Team startet mit der Ausrüstung des Kapitels.", // German
        "Dernier chapitre de la campagne : réveillez-vous sur le porte-avions, défendez la flotte attaquée et réglez vos comptes avec le gigantesque vaisseau extraterrestre. L'équipe commence avec l'équipement du chapitre.", // French
        "Ultimo capitolo della campagna: svegliati sulla portaerei, difendi la flotta sotto attacco e regola i conti con la gigantesca nave aliena. La squadra inizia con l'equipaggiamento del capitolo.", // Italian
        "Último capítulo de la campaña: despierta en el portaaviones, defiende la flota atacada y ajusta cuentas con la gigantesca nave alienígena. El equipo empieza con el equipamiento del capítulo.", // Spanish
        "Последняя глава кампании: очнитесь на авианосце, защитите атакованный флот и сведите счёты с гигантским кораблём пришельцев. Команда начинает со снаряжением главы.", // Russian
        "Ostatni rozdział kampanii: obudź się na lotniskowcu, obroń zaatakowaną flotę i rozlicz się z gigantycznym statkiem obcych. Drużyna zaczyna z wyposażeniem rozdziału.", // Polish
        "Poslední kapitola kampaně: probuď se na letadlové lodi, ubraň napadenou flotilu a zúčtuj s obří mimozemskou lodí. Tým začíná s výbavou kapitoly.", // Czech
        "A hadjárat utolsó fejezete: ébredj fel a repülőgép-hordozón, védd meg a megtámadott flottát, és számolj le az óriási idegen hajóval. A csapat a fejezet felszerelésével indul.", // Hungarian
        "キャンペーン最終チャプター：空母で目覚め、攻撃を受ける艦隊を守り、巨大な異星船と決着をつけろ。チームはチャプターの装備で開始します。", // Japanese
    } },
    { "revive_title", {
        "DOWN", // English
        "YERE DÜŞTÜN", // Turkish
        "AM BODEN", // German
        "À TERRE", // French
        "A TERRA", // Italian
        "DERRIBADO", // Spanish
        "ВЫ РАНЕНЫ", // Russian
        "LEŻYSZ", // Polish
        "JSI NA ZEMI", // Czech
        "LEESTÉL", // Hungarian
        "ダウン", // Japanese
    } },
    { "revive_wait", {
        "Hold on until a teammate reaches you and revives you", // English
        "Bir takım arkadaşın gelip seni kaldırana kadar dayan", // Turkish
        "Halte durch, bis ein Teamkamerad dich erreicht und wiederbelebt", // German
        "Tenez bon jusqu'à ce qu'un coéquipier vous rejoigne et vous réanime", // French
        "Resisti finché un compagno non ti raggiunge e ti rianima", // Italian
        "Aguanta hasta que un compañero llegue y te reanime", // Spanish
        "Держитесь, пока товарищ не доберётся до вас и не поднимет", // Russian
        "Wytrzymaj, aż towarzysz do ciebie dotrze i cię podniesie", // Polish
        "Vydrž, dokud se k tobě nedostane spoluhráč a neoživí tě", // Czech
        "Tarts ki, amíg egy csapattárs odaér és felsegít", // Hungarian
        "仲間が駆けつけて蘇生するまで耐えろ", // Japanese
    } },
    { "revive_status_bleeding", {
        "BLEEDING OUT", // English
        "KAN KAYBEDİYORSUN", // Turkish
        "DU VERBLUTEST", // German
        "HÉMORRAGIE", // French
        "STAI SANGUINANDO", // Italian
        "DESANGRÁNDOTE", // Spanish
        "ИСТЕКАЕТЕ КРОВЬЮ", // Russian
        "WYKRWAWIASZ SIĘ", // Polish
        "VYKRVÁCÍŠ", // Czech
        "ELVÉRZEL", // Hungarian
        "失血中", // Japanese
    } },
    { "revive_status_reviving", {
        "BEING REVIVED {0}%", // English
        "KALDIRILIYORSUN %{0}", // Turkish
        "WIEDERBELEBUNG {0} %", // German
        "RÉANIMATION {0} %", // French
        "RIANIMAZIONE {0}%", // Italian
        "REANIMANDO {0}%", // Spanish
        "ВАС ПОДНИМАЮТ {0}%", // Russian
        "PODNOSZENIE {0}%", // Polish
        "OŽIVOVÁNÍ {0} %", // Czech
        "FELSEGÍTÉS {0}%", // Hungarian
        "蘇生中 {0}%", // Japanese
    } },
    { "revive_marker", {
        "{0} - {1} s", // English
        "{0} - {1} sn", // Turkish
        "{0} - {1} s", // German
        "{0} - {1} s", // French
        "{0} - {1} s", // Italian
        "{0} - {1} s", // Spanish
        "{0} - {1} с", // Russian
        "{0} - {1} s", // Polish
        "{0} - {1} s", // Czech
        "{0} - {1} mp", // Hungarian
        "{0} - {1}秒", // Japanese
    } },
    { "revive_prompt", {
        "HOLD: REVIVE {0}", // English
        "BASILI TUT: {0} KALDIR", // Turkish
        "HALTEN: {0} WIEDERBELEBEN", // German
        "MAINTENIR : RÉANIMER {0}", // French
        "TIENI PREMUTO: RIANIMA {0}", // Italian
        "MANTÉN: REANIMAR A {0}", // Spanish
        "УДЕРЖИВАТЬ: ПОДНЯТЬ {0}", // Russian
        "PRZYTRZYMAJ: PODNIEŚ {0}", // Polish
        "PODRŽ: OŽIVIT {0}", // Czech
        "TARTSD LENYOMVA: {0} FELSEGÍTÉSE", // Hungarian
        "長押し：{0}を蘇生", // Japanese
    } },
    { "revive_bar_reviving", {
        "REVIVING {0}", // English
        "{0} KALDIRILIYOR", // Turkish
        "{0} WIRD WIEDERBELEBT", // German
        "RÉANIMATION DE {0}", // French
        "RIANIMAZIONE DI {0}", // Italian
        "REANIMANDO A {0}", // Spanish
        "ПОДНИМАЕМ: {0}", // Russian
        "PODNOSZENIE: {0}", // Polish
        "OŽIVOVÁNÍ: {0}", // Czech
        "{0} FELSEGÍTÉSE", // Hungarian
        "{0}を蘇生中", // Japanese
    } },
    { "revive_teammate_down", {
        "{0} is down!", // English
        "{0} yere düştü!", // Turkish
        "{0} ist am Boden!", // German
        "{0} est à terre !", // French
        "{0} è a terra!", // Italian
        "¡{0} ha caído!", // Spanish
        "{0} ранен!", // Russian
        "{0} leży!", // Polish
        "{0} je na zemi!", // Czech
        "{0} elesett!", // Hungarian
        "{0}がダウン！", // Japanese
    } },
    { "kill_soldier", {
        "Soldier", // English
        "Asker", // Turkish
        "Soldat", // German
        "Soldat", // French
        "Soldato", // Italian
        "Soldado", // Spanish
        "Солдат", // Russian
        "Żołnierz", // Polish
        "Voják", // Czech
        "Katona", // Hungarian
        "兵士", // Japanese
    } },
    { "kill_ally", {
        "Ally", // English
        "Müttefik", // Turkish
        "Verbündeter", // German
        "Allié", // French
        "Alleato", // Italian
        "Aliado", // Spanish
        "Союзник", // Russian
        "Sojusznik", // Polish
        "Spojenec", // Czech
        "Szövetséges", // Hungarian
        "味方", // Japanese
    } },
    { "kill_civilian", {
        "Civilian", // English
        "Sivil", // Turkish
        "Zivilist", // German
        "Civil", // French
        "Civile", // Italian
        "Civil", // Spanish
        "Мирный житель", // Russian
        "Cywil", // Polish
        "Civilista", // Czech
        "Civil", // Hungarian
        "民間人", // Japanese
    } },
    { "kill_alien", {
        "Alien", // English
        "Uzaylı", // Turkish
        "Alien", // German
        "Alien", // French
        "Alieno", // Italian
        "Alienígena", // Spanish
        "Пришелец", // Russian
        "Obcy", // Polish
        "Mimozemšťan", // Czech
        "Idegen", // Hungarian
        "エイリアン", // Japanese
    } },
    { "kill_korean", {
        "Korean Soldier", // English
        "Koreli Asker", // Turkish
        "Koreanischer Soldat", // German
        "Soldat coréen", // French
        "Soldato coreano", // Italian
        "Soldado coreano", // Spanish
        "Корейский солдат", // Russian
        "Koreański żołnierz", // Polish
        "Korejský voják", // Czech
        "Koreai katona", // Hungarian
        "朝鮮兵", // Japanese
    } },
    { "kill_officer", {
        "Officer", // English
        "Subay", // Turkish
        "Offizier", // German
        "Officier", // French
        "Ufficiale", // Italian
        "Oficial", // Spanish
        "Офицер", // Russian
        "Oficer", // Polish
        "Důstojník", // Czech
        "Tiszt", // Hungarian
        "将校", // Japanese
    } },
    { "kill_special_forces", {
        "Special Forces", // English
        "Özel Kuvvetler", // Turkish
        "Spezialeinheit", // German
        "Forces spéciales", // French
        "Forze speciali", // Italian
        "Fuerzas especiales", // Spanish
        "Спецназовец", // Russian
        "Komandos", // Polish
        "Speciální jednotky", // Czech
        "Különleges egység", // Hungarian
        "特殊部隊", // Japanese
    } },
    { "kill_nanosuit", {
        "Nanosuit Soldier", // English
        "Nanosuit Askeri", // Turkish
        "Nanosuit-Soldat", // German
        "Soldat en nanosuit", // French
        "Soldato in nanotuta", // Italian
        "Soldado con nanotraje", // Spanish
        "Солдат в нанокостюме", // Russian
        "Żołnierz w nanokombinezonie", // Polish
        "Voják v nanoobleku", // Czech
        "Nanoruhás katona", // Hungarian
        "ナノスーツ兵", // Japanese
    } },
    { "kill_sniper", {
        "Sniper", // English
        "Keskin Nişancı", // Turkish
        "Scharfschütze", // German
        "Tireur d'élite", // French
        "Cecchino", // Italian
        "Francotirador", // Spanish
        "Снайпер", // Russian
        "Snajper", // Polish
        "Odstřelovač", // Czech
        "Mesterlövész", // Hungarian
        "狙撃兵", // Japanese
    } },
    { "kill_pilot", {
        "Pilot", // English
        "Pilot", // Turkish
        "Pilot", // German
        "Pilote", // French
        "Pilota", // Italian
        "Piloto", // Spanish
        "Пилот", // Russian
        "Pilot", // Polish
        "Pilot", // Czech
        "Pilóta", // Hungarian
        "パイロット", // Japanese
    } },
    { "kill_driver", {
        "Driver", // English
        "Sürücü", // Turkish
        "Fahrer", // German
        "Conducteur", // French
        "Conducente", // Italian
        "Conductor", // Spanish
        "Водитель", // Russian
        "Kierowca", // Polish
        "Řidič", // Czech
        "Sofőr", // Hungarian
        "操縦手", // Japanese
    } },
    { "kill_us_soldier", {
        "US Soldier", // English
        "ABD Askeri", // Turkish
        "US-Soldat", // German
        "Soldat américain", // French
        "Soldato americano", // Italian
        "Soldado estadounidense", // Spanish
        "Американский солдат", // Russian
        "Amerykański żołnierz", // Polish
        "Americký voják", // Czech
        "Amerikai katona", // Hungarian
        "米軍兵士", // Japanese
    } },
    { "kill_crew", {
        "Crew Member", // English
        "Gemi Personeli", // Turkish
        "Besatzungsmitglied", // German
        "Membre d'équipage", // French
        "Membro dell'equipaggio", // Italian
        "Tripulante", // Spanish
        "Член экипажа", // Russian
        "Członek załogi", // Polish
        "Člen posádky", // Czech
        "Legénységi tag", // Hungarian
        "乗組員", // Japanese
    } },
    { "kill_scientist", {
        "Scientist", // English
        "Bilim İnsanı", // Turkish
        "Wissenschaftler", // German
        "Scientifique", // French
        "Scienziato", // Italian
        "Científico", // Spanish
        "Учёный", // Russian
        "Naukowiec", // Polish
        "Vědec", // Czech
        "Tudós", // Hungarian
        "科学者", // Japanese
    } },
    { "kill_trooper", {
        "Trooper", // English
        "Trooper", // Turkish
        "Trooper", // German
        "Trooper", // French
        "Trooper", // Italian
        "Trooper", // Spanish
        "Трупер", // Russian
        "Trooper", // Polish
        "Trooper", // Czech
        "Trooper", // Hungarian
        "トルーパー", // Japanese
    } },
    { "kill_scout", {
        "Scout", // English
        "Scout", // Turkish
        "Scout", // German
        "Scout", // French
        "Scout", // Italian
        "Scout", // Spanish
        "Скаут", // Russian
        "Scout", // Polish
        "Scout", // Czech
        "Scout", // Hungarian
        "スカウト", // Japanese
    } },
    { "kill_hunter", {
        "Hunter", // English
        "Hunter", // Turkish
        "Hunter", // German
        "Hunter", // French
        "Hunter", // Italian
        "Hunter", // Spanish
        "Охотник", // Russian
        "Hunter", // Polish
        "Hunter", // Czech
        "Hunter", // Hungarian
        "ハンター", // Japanese
    } },
    { "kill_animal", {
        "Animal", // English
        "Hayvan", // Turkish
        "Tier", // German
        "Animal", // French
        "Animale", // Italian
        "Animal", // Spanish
        "Животное", // Russian
        "Zwierzę", // Polish
        "Zvíře", // Czech
        "Állat", // Hungarian
        "動物", // Japanese
    } },
};
}

namespace
{
// The localization manager knows the language once the game has started; the
// language cannot change while the game runs.
int LanguageIndex()
{
    static int index = -1;
    if (index >= 0) return index;
    ILocalizationManager* localization = gEnv && gEnv->pSystem ? gEnv->pSystem->GetLocalizationManager() : nullptr;
    const char* language = localization ? localization->GetLanguage() : nullptr;
    // -coop_language <name> shows another language's texts, for tests.
    if (const ICmdLineArg* forced = gEnv && gEnv->pSystem ? gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_language") : nullptr)
        language = forced->GetValue();
    if (!language || !*language) return 0;
    index = 0;
    for (int i = 0; i < LanguageCount; ++i)
        if (!stricmp(Languages[i], language)) index = i;
    CryLogAlways("[CrysisCoop] TEXT language=%s using=%s", language, Languages[index]);
    return index;
}

const SText* Find(const char* key)
{
    for (const SText& text : Texts)
        if (key && !strcmp(text.key, key)) return &text;
    return nullptr;
}

void Replace(string& text, const char* marker, const char* value)
{
    const size_t found = text.find(marker);
    if (found != string::npos) text.replace(found, strlen(marker), value ? value : "");
}
}

const char* CoopText::Get(const char* key)
{
    const SText* text = Find(key);
    return text ? text->text[LanguageIndex()] : key;
}

string CoopText::Format(const char* key, const char* first, const char* second)
{
    string text = Get(key);
    Replace(text, "{0}", first);
    Replace(text, "{1}", second);
    return text;
}

const char* CoopText::Localize(const char* text)
{
    const char Prefix[] = "@coop_";
    if (!text || strncmp(text, Prefix, sizeof(Prefix) - 1)) return text;
    const SText* found = Find(text + sizeof(Prefix) - 1);
    return found ? found->text[LanguageIndex()] : text;
}

const string& CoopText::Packed()
{
    static string packed;
    static int packedLanguage = -1;
    if (packedLanguage != LanguageIndex())
    {
        packedLanguage = LanguageIndex();
        packed.clear();
        for (const SText& text : Texts)
        {
            packed += text.key;
            packed += '\x1f';
            packed += text.text[packedLanguage];
            packed += '\x1e';
        }
    }
    return packed;
}
