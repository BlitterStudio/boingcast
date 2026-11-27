#!/usr/bin/env python3
"""Write locale/<lang>.ct from the translation tables below (drafts: to be
read by a native speaker before a release). Order = BoingCast.cd order."""
import os, sys
sys.path.insert(0, os.path.dirname(__file__))
from catalog import read_cd

T = {}
T["deutsch"] = ("ISO-8859-1", [
 "BoingCast...", "BoingCast", "Lautstärke", "Stopp", "Suchen", "Adresse...", "Über...", "Bereit",
 "Suche...", "Verbinde mit %s...", "Kopple mit %s...", "Streamt zu %s", "Fehler: %s",
 "Keine Empfänger gefunden", "AirPlay 2", "AirPlay 2, Code", "AirPlay 1", "Passwort", "nicht unterstützt",
 '"%s" zeigt einen vierstelligen Code.\\nBitte hier eingeben:', "Code", "Koppeln", "Abbrechen",
 'Kopple mit "%s"...', "BoingCast: Empfänger hinzufügen", "Name", "Adresse", "Port", "Art",
 "Apple TV (Code)", "HomePod, Mac", "AirPlay 1", "AirPlay 1, Passwort", "Sichern", "OK", "Erneut|OK",
 "Über BoingCast", "BoingCast", "Dieser Amiga", "Verbindung", "Tasten, ARexx", "Kopieren", "Schließen",
 "Kein TCP/IP-Stack aktiv.", "Empfänger nicht erreichbar.", "Der Empfänger hat die Verbindung beendet.",
 "Der Empfänger antwortet nicht.", "Unerwartete Antwort vom Empfänger.",
 "Der Empfänger lehnt das Koppeln ab. AirPlay für alle im selben Netz erlauben.",
 "Der Code war falsch.", "Dieser Empfänger nutzt eine nicht unterstützte Kopplung.",
 "Die Verschlüsselungsprüfung ist fehlgeschlagen.", "Das Netz ist zu langsam für den Stream.",
 "Dieser Amiga ist zu langsam für diesen Empfänger.", "Nicht genug Speicher.",
 "Auch hier abspielen", "synchron", "direkt", "Diese Datei kann nicht abgespielt werden.", "Der Code gilt nur kurze Zeit."])
T["polski"] = ("ISO-8859-2", [
 "BoingCast...", "BoingCast", "Głośność", "Stop", "Szukaj", "Adres...", "O programie...", "Gotowy",
 "Szukam...", "Łączę z %s...", "Paruję z %s...", "Strumień do %s", "Błąd: %s",
 "Nie znaleziono odbiorników", "AirPlay 2", "AirPlay 2, kod", "AirPlay 1", "hasło", "nieobsługiwany",
 '"%s" pokazuje czterocyfrowy kod.\\nWpisz go tutaj:', "Kod", "Paruj", "Anuluj",
 'Parowanie z "%s"...', "BoingCast: dodaj odbiornik", "Nazwa", "Adres", "Port", "Rodzaj",
 "Apple TV (kod)", "HomePod, Mac", "AirPlay 1", "AirPlay 1, hasło", "Zapisz", "OK", "Ponów|OK",
 "O BoingCast", "BoingCast", "Ta Amiga", "Połączenie", "Klawisze, ARexx", "Kopiuj", "Zamknij",
 "Nie działa żaden stos TCP/IP.", "Nie można połączyć z odbiornikiem.", "Odbiornik zamknął połączenie.",
 "Odbiornik nie odpowiada.", "Nieoczekiwana odpowiedź odbiornika.",
 "Odbiornik odmówił parowania. Zezwól na AirPlay dla wszystkich w tej sieci.",
 "Kod był błędny.", "Ten odbiornik używa nieobsługiwanego parowania.",
 "Kontrola szyfrowania nie powiodła się.", "Sieć jest za wolna dla strumienia.",
 "Ta Amiga jest za wolna dla tego odbiornika.", "Za mało pamięci.",
 "Graj też tutaj", "synchronicznie", "bezpośrednio", "Tego pliku nie można odtworzyć.", "Kod jest ważny tylko przez krótki czas."])
T["français"] = ("ISO-8859-1", [
 "BoingCast...", "BoingCast", "Volume", "Arrêt", "Chercher", "Adresse...", "À propos...", "Prêt",
 "Recherche...", "Connexion à %s...", "Appairage avec %s...", "Diffusion vers %s", "Erreur : %s",
 "Aucun récepteur trouvé", "AirPlay 2", "AirPlay 2, code", "AirPlay 1", "mot de passe", "non pris en charge",
 '"%s" affiche un code à quatre chiffres.\\nVeuillez le saisir ici :', "Code", "Appairer", "Annuler",
 'Appairage avec "%s"...', "BoingCast : ajouter récepteur", "Nom", "Adresse", "Port", "Type",
 "Apple TV (code)", "HomePod, Mac", "AirPlay 1", "AirPlay 1, mot passe", "Sauver", "OK", "Réessayer|OK",
 "À propos de BoingCast", "BoingCast", "Cet Amiga", "Connexion", "Touches, ARexx", "Copier", "Fermer",
 "Aucune pile TCP/IP active.", "Récepteur injoignable.", "Le récepteur a fermé la connexion.",
 "Le récepteur ne répond pas.", "Réponse inattendue du récepteur.",
 "Le récepteur refuse l'appairage. Autorisez AirPlay pour tous sur ce réseau.",
 "Le code était faux.", "Ce récepteur utilise un appairage non pris en charge.",
 "Le contrôle du chiffrement a échoué.", "Le réseau est trop lent pour le flux.",
 "Cet Amiga est trop lent pour ce récepteur.", "Mémoire insuffisante.",
 "Jouer aussi ici", "synchrone", "direct", "Ce fichier ne peut pas être lu.", "Le code n'est valable que peu de temps."])
T["español"] = ("ISO-8859-1", [
 "BoingCast...", "BoingCast", "Volumen", "Parar", "Buscar", "Dirección...", "Acerca de...", "Listo",
 "Buscando...", "Conectando con %s...", "Emparejando con %s...", "Emitiendo a %s", "Error: %s",
 "No se encontraron receptores", "AirPlay 2", "AirPlay 2, código", "AirPlay 1", "contraseña", "no soportado",
 '"%s" muestra un código de cuatro cifras.\\nIntrodúzcalo aquí:', "Código", "Emparejar", "Cancelar",
 'Emparejando con "%s"...', "BoingCast: añadir receptor", "Nombre", "Dirección", "Puerto", "Tipo",
 "Apple TV (código)", "HomePod, Mac", "AirPlay 1", "AirPlay 1, contraseña", "Guardar", "OK", "Reintentar|OK",
 "Acerca de BoingCast", "BoingCast", "Este Amiga", "Conexión", "Teclas, ARexx", "Copiar", "Cerrar",
 "No hay pila TCP/IP activa.", "No se puede alcanzar el receptor.", "El receptor cerró la conexión.",
 "El receptor no responde.", "Respuesta inesperada del receptor.",
 "El receptor rechazó el emparejamiento. Permita AirPlay a todos en la red.",
 "El código era incorrecto.", "Este receptor usa un emparejamiento no soportado.",
 "Falló la comprobación del cifrado.", "La red es demasiado lenta para el flujo.",
 "Este Amiga es demasiado lento para este receptor.", "Memoria insuficiente.",
 "Sonar también aquí", "sincronizado", "directo", "Este archivo no se puede reproducir.", "El código solo es válido poco tiempo."])
T["italiano"] = ("ISO-8859-1", [
 "BoingCast...", "BoingCast", "Volume", "Stop", "Cerca", "Indirizzo...", "Info...", "Pronto",
 "Ricerca...", "Connessione a %s...", "Abbinamento con %s...", "Trasmette a %s", "Errore: %s",
 "Nessun ricevitore trovato", "AirPlay 2", "AirPlay 2, codice", "AirPlay 1", "password", "non supportato",
 '"%s" mostra un codice di quattro cifre.\\nInseriscilo qui:', "Codice", "Abbina", "Annulla",
 'Abbinamento con "%s"...', "BoingCast: aggiungi ricevitore", "Nome", "Indirizzo", "Porta", "Tipo",
 "Apple TV (codice)", "HomePod, Mac", "AirPlay 1", "AirPlay 1, password", "Salva", "OK", "Riprova|OK",
 "Informazioni su BoingCast", "BoingCast", "Questo Amiga", "Connessione", "Tasti, ARexx", "Copia", "Chiudi",
 "Nessuno stack TCP/IP attivo.", "Ricevitore non raggiungibile.", "Il ricevitore ha chiuso la connessione.",
 "Il ricevitore non risponde.", "Risposta inattesa dal ricevitore.",
 "Il ricevitore rifiuta l'abbinamento. Consenti AirPlay a tutti sulla rete.",
 "Il codice era sbagliato.", "Questo ricevitore usa un abbinamento non supportato.",
 "Controllo della cifratura fallito.", "La rete è troppo lenta per il flusso.",
 "Questo Amiga è troppo lento per questo ricevitore.", "Memoria insufficiente.",
 "Suona anche qui", "sincrono", "diretto", "Questo file non può essere riprodotto.", "Il codice vale solo per poco tempo."])
T["suomi"] = ("ISO-8859-1", [
 "BoingCast...", "BoingCast", "Äänenvoim.", "Pysäytä", "Etsi", "Osoite...", "Tietoja...", "Valmis",
 "Etsitään...", "Yhdistetään: %s...", "Paritetaan: %s...", "Suoratoisto: %s", "Virhe: %s",
 "Vastaanottimia ei löytynyt", "AirPlay 2", "AirPlay 2, koodi", "AirPlay 1", "salasana", "ei tuettu",
 '"%s" näyttää nelinumeroisen koodin.\\nSyötä se tähän:', "Koodi", "Paritä", "Peruuta",
 'Paritetaan "%s"...', "BoingCast: lisää vastaanotin", "Nimi", "Osoite", "Portti", "Tyyppi",
 "Apple TV (koodi)", "HomePod, Mac", "AirPlay 1", "AirPlay 1, salasana", "Tallenna", "OK", "Uudelleen|OK",
 "Tietoja BoingCastista", "BoingCast", "Tämä Amiga", "Yhteys", "Näppäimet, ARexx", "Kopioi", "Sulje",
 "TCP/IP-pinoa ei ole käynnissä.", "Vastaanotinta ei tavoiteta.", "Vastaanotin sulki yhteyden.",
 "Vastaanotin ei vastaa.", "Odottamaton vastaus vastaanottimelta.",
 "Vastaanotin kieltäytyi parituksesta. Salli AirPlay kaikille samassa verkossa.",
 "Koodi oli väärä.", "Tämä vastaanotin käyttää tukematonta paritusta.",
 "Salauksen tarkistus epäonnistui.", "Verkko on liian hidas suoratoistolle.",
 "Tämä Amiga on liian hidas tälle vastaanottimelle.", "Muisti ei riitä.",
 "Soita myös tässä", "tahdissa", "suoraan", "Tätä tiedostoa ei voi toistaa.", "Koodi on voimassa vain hetken."])
T["svenska"] = ("ISO-8859-1", [
 "BoingCast...", "BoingCast", "Volym", "Stopp", "Sök", "Adress...", "Om...", "Klar",
 "Söker...", "Ansluter till %s...", "Parkopplar med %s...", "Strömmar till %s", "Fel: %s",
 "Inga mottagare hittades", "AirPlay 2", "AirPlay 2, kod", "AirPlay 1", "lösenord", "stöds inte",
 '"%s" visar en fyrsiffrig kod.\\nSkriv in den här:', "Kod", "Parkoppla", "Avbryt",
 'Parkopplar med "%s"...', "BoingCast: lägg till mottagare", "Namn", "Adress", "Port", "Typ",
 "Apple TV (kod)", "HomePod, Mac", "AirPlay 1", "AirPlay 1, lösenord", "Spara", "OK", "Försök igen|OK",
 "Om BoingCast", "BoingCast", "Denna Amiga", "Anslutning", "Tangenter, ARexx", "Kopiera", "Stäng",
 "Ingen TCP/IP-stack körs.", "Kan inte nå mottagaren.", "Mottagaren stängde anslutningen.",
 "Mottagaren svarar inte.", "Oväntat svar från mottagaren.",
 "Mottagaren nekade parkoppling. Tillåt AirPlay för alla i samma nätverk.",
 "Koden var fel.", "Mottagaren använder en parkoppling som inte stöds.",
 "Krypteringskontrollen misslyckades.", "Nätverket är för långsamt för strömmen.",
 "Denna Amiga är för långsam för mottagaren.", "Inte tillräckligt med minne.",
 "Spela även här", "synkront", "direkt", "Filen kan inte spelas upp.", "Koden gäller bara en kort stund."])
T["dansk"] = ("ISO-8859-1", [
 "BoingCast...", "BoingCast", "Lydstyrke", "Stop", "Søg", "Adresse...", "Om...", "Klar",
 "Søger...", "Forbinder til %s...", "Parrer med %s...", "Streamer til %s", "Fejl: %s",
 "Ingen modtagere fundet", "AirPlay 2", "AirPlay 2, kode", "AirPlay 1", "adgangskode", "understøttes ikke",
 '"%s" viser en firecifret kode.\\nIndtast den her:', "Kode", "Par", "Annullér",
 'Parrer med "%s"...', "BoingCast: tilføj modtager", "Navn", "Adresse", "Port", "Type",
 "Apple TV (kode)", "HomePod, Mac", "AirPlay 1", "AirPlay 1, kode", "Gem", "OK", "Prøv igen|OK",
 "Om BoingCast", "BoingCast", "Denne Amiga", "Forbindelse", "Taster, ARexx", "Kopiér", "Luk",
 "Ingen TCP/IP-stak kører.", "Kan ikke nå modtageren.", "Modtageren lukkede forbindelsen.",
 "Modtageren svarer ikke.", "Uventet svar fra modtageren.",
 "Modtageren afviste parring. Tillad AirPlay for alle på samme netværk.",
 "Koden var forkert.", "Modtageren bruger en parring, der ikke understøttes.",
 "Krypteringskontrollen mislykkedes.", "Netværket er for langsomt til streamen.",
 "Denne Amiga er for langsom til modtageren.", "Ikke nok hukommelse.",
 "Afspil også her", "synkront", "direkte", "Filen kan ikke afspilles.", "Koden gælder kun kort tid."])
T["czech"] = ("ISO-8859-2", [
 "BoingCast...", "BoingCast", "Hlasitost", "Stop", "Hledat", "Adresa...", "O programu...", "Připraveno",
 "Hledám...", "Připojuji k %s...", "Páruji s %s...", "Vysílám do %s", "Chyba: %s",
 "Nenalezen žádný přijímač", "AirPlay 2", "AirPlay 2, kód", "AirPlay 1", "heslo", "nepodporováno",
 '"%s" ukazuje čtyřmístný kód.\\nZadejte jej zde:', "Kód", "Spárovat", "Zrušit",
 'Párování s "%s"...', "BoingCast: přidat přijímač", "Název", "Adresa", "Port", "Druh",
 "Apple TV (kód)", "HomePod, Mac", "AirPlay 1", "AirPlay 1, heslo", "Uložit", "OK", "Znovu|OK",
 "O BoingCast", "BoingCast", "Tato Amiga", "Spojení", "Klávesy, ARexx", "Kopírovat", "Zavřít",
 "Neběží žádný TCP/IP stack.", "Přijímač je nedostupný.", "Přijímač ukončil spojení.",
 "Přijímač neodpovídá.", "Neočekávaná odpověď přijímače.",
 "Přijímač odmítl párování. Povolte AirPlay všem ve stejné síti.",
 "Kód byl chybný.", "Tento přijímač používá nepodporované párování.",
 "Kontrola šifrování selhala.", "Síť je pro přenos příliš pomalá.",
 "Tato Amiga je pro tento přijímač příliš pomalá.", "Nedostatek paměti.",
 "Hrát i zde", "synchronně", "přímo", "Tento soubor nelze přehrát.", "Kód platí jen krátce."])
T["slovak"] = ("ISO-8859-2", [
 "BoingCast...", "BoingCast", "Hlasitosť", "Stop", "Hľadať", "Adresa...", "O programe...", "Pripravené",
 "Hľadám...", "Pripájam k %s...", "Párujem s %s...", "Vysielam do %s", "Chyba: %s",
 "Nenašiel sa žiadny prijímač", "AirPlay 2", "AirPlay 2, kód", "AirPlay 1", "heslo", "nepodporované",
 '"%s" zobrazuje štvormiestny kód.\\nZadajte ho sem:', "Kód", "Spárovať", "Zrušiť",
 'Párovanie s "%s"...', "BoingCast: pridať prijímač", "Názov", "Adresa", "Port", "Druh",
 "Apple TV (kód)", "HomePod, Mac", "AirPlay 1", "AirPlay 1, heslo", "Uložiť", "OK", "Znova|OK",
 "O BoingCast", "BoingCast", "Táto Amiga", "Spojenie", "Klávesy, ARexx", "Kopírovať", "Zavrieť",
 "Nebeží žiadny TCP/IP stack.", "Prijímač je nedostupný.", "Prijímač ukončil spojenie.",
 "Prijímač neodpovedá.", "Neočakávaná odpoveď prijímača.",
 "Prijímač odmietol párovanie. Povoľte AirPlay všetkým v tej istej sieti.",
 "Kód bol chybný.", "Tento prijímač používa nepodporované párovanie.",
 "Kontrola šifrovania zlyhala.", "Sieť je na prenos príliš pomalá.",
 "Táto Amiga je pre tento prijímač príliš pomalá.", "Nedostatok pamäte.",
 "Hrať aj tu", "synchrónne", "priamo", "Tento súbor nie je možné prehrať.", "Kód platí iba krátko."])
T["magyar"] = ("ISO-8859-2", [
 "BoingCast...", "BoingCast", "Hangerő", "Állj", "Keresés", "Cím...", "Névjegy...", "Kész",
 "Keresés...", "Kapcsolódás: %s...", "Párosítás: %s...", "Közvetítés: %s", "Hiba: %s",
 "Nincs vevő", "AirPlay 2", "AirPlay 2, kód", "AirPlay 1", "jelszó", "nem támogatott",
 '"%s" négyjegyű kódot mutat.\\nÍrja be ide:', "Kód", "Párosít", "Mégse",
 'Párosítás: "%s"...', "BoingCast: vevő hozzáadása", "Név", "Cím", "Port", "Fajta",
 "Apple TV (kód)", "HomePod, Mac", "AirPlay 1", "AirPlay 1, jelszó", "Mentés", "OK", "Újra|OK",
 "A BoingCast névjegye", "BoingCast", "Ez az Amiga", "Kapcsolat", "Billentyűk, ARexx", "Másolás", "Bezárás",
 "Nem fut TCP/IP verem.", "A vevő nem érhető el.", "A vevő bontotta a kapcsolatot.",
 "A vevő nem válaszol.", "Váratlan válasz a vevőtől.",
 "A vevő elutasította a párosítást. Engedélyezze az AirPlayt mindenkinek a hálózaton.",
 "A kód hibás volt.", "Ez a vevő nem támogatott párosítást használ.",
 "A titkosítás ellenőrzése sikertelen.", "A hálózat túl lassú a közvetítéshez.",
 "Ez az Amiga túl lassú ehhez a vevőhöz.", "Nincs elég memória.",
 "Itt is szóljon", "szinkronban", "közvetlenül", "Ez a fájl nem játszható le.", "A kód csak rövid ideig érvényes."])
T["russian"] = ("Amiga-1251", [
 "BoingCast...", "BoingCast", "Громкость", "Стоп", "Поиск", "Адрес...", "О программе...", "Готов",
 "Поиск...", "Подключение к %s...", "Сопряжение с %s...", "Трансляция на %s", "Ошибка: %s",
 "Приёмники не найдены", "AirPlay 2", "AirPlay 2, код", "AirPlay 1", "пароль", "не поддерж.",
 '"%s" показывает четырёхзначный код.\\nВведите его здесь:', "Код", "Связать", "Отмена",
 'Сопряжение с "%s"...', "BoingCast: добавить приёмник", "Имя", "Адрес", "Порт", "Тип",
 "Apple TV (код)", "HomePod, Mac", "AirPlay 1", "AirPlay 1, пароль", "Сохранить", "OK", "Повтор|OK",
 "О BoingCast", "BoingCast", "Эта Amiga", "Соединение", "Клавиши, ARexx", "Копировать", "Закрыть",
 "Стек TCP/IP не запущен.", "Приёмник недоступен.", "Приёмник закрыл соединение.",
 "Приёмник не отвечает.", "Неожиданный ответ приёмника.",
 "Приёмник отклонил сопряжение. Разрешите AirPlay для всех в этой сети.",
 "Неверный код.", "Приёмник использует неподдерживаемое сопряжение.",
 "Проверка шифрования не удалась.", "Сеть слишком медленная для потока.",
 "Эта Amiga слишком медленная для приёмника.", "Недостаточно памяти.",
 "Играть и здесь", "синхронно", "напрямую", "Этот файл нельзя воспроизвести.", "Код действует недолго."])
T["greek"] = ("ISO-8859-7", [
 "BoingCast...", "BoingCast", "Ένταση", "Διακοπή", "Αναζήτηση", "Διεύθυνση...", "Σχετικά...", "Έτοιμο",
 "Αναζήτηση...", "Σύνδεση με %s...", "Σύζευξη με %s...", "Ροή προς %s", "Σφάλμα: %s",
 "Δεν βρέθηκαν δέκτες", "AirPlay 2", "AirPlay 2, κωδικός", "AirPlay 1", "κωδικός", "δεν υποστηρ.",
 '"%s" δείχνει τετραψήφιο κωδικό.\\nΠληκτρολογήστε τον εδώ:', "Κωδικός", "Σύζευξη", "Άκυρο",
 'Σύζευξη με "%s"...', "BoingCast: προσθήκη δέκτη", "Όνομα", "Διεύθυνση", "Θύρα", "Είδος",
 "Apple TV (κωδικός)", "HomePod, Mac", "AirPlay 1", "AirPlay 1, κωδικός", "Αποθήκευση", "OK", "Ξανά|OK",
 "Σχετικά με BoingCast", "BoingCast", "Αυτή η Amiga", "Σύνδεση", "Πλήκτρα, ARexx", "Αντιγραφή", "Κλείσιμο",
 "Δεν τρέχει στοίβα TCP/IP.", "Ο δέκτης δεν είναι προσβάσιμος.", "Ο δέκτης έκλεισε τη σύνδεση.",
 "Ο δέκτης δεν απαντά.", "Απρόσμενη απάντηση από τον δέκτη.",
 "Ο δέκτης αρνήθηκε τη σύζευξη. Επιτρέψτε το AirPlay για όλους στο δίκτυο.",
 "Ο κωδικός ήταν λάθος.", "Ο δέκτης χρησιμοποιεί μη υποστηριζόμενη σύζευξη.",
 "Ο έλεγχος κρυπτογράφησης απέτυχε.", "Το δίκτυο είναι πολύ αργό για τη ροή.",
 "Αυτή η Amiga είναι πολύ αργή για τον δέκτη.", "Δεν υπάρχει αρκετή μνήμη.",
 "Παίξε και εδώ", "συγχρονισμένα", "άμεσα", "Αυτό το αρχείο δεν μπορεί να αναπαραχθεί.", "Ο κωδικός ισχύει για λίγο."])
T["türkçe"] = ("ISO-8859-9", [
 "BoingCast...", "BoingCast", "Ses", "Dur", "Ara", "Adres...", "Hakkında...", "Hazır",
 "Aranıyor...", "%s ile bağlanılıyor...", "%s ile eşleniyor...", "%s cihazına yayın", "Hata: %s",
 "Alıcı bulunamadı", "AirPlay 2", "AirPlay 2, kod", "AirPlay 1", "parola", "desteklenmiyor",
 '"%s" dört haneli bir kod gösteriyor.\\nLütfen buraya girin:', "Kod", "Eşle", "İptal",
 '"%s" ile eşleniyor...', "BoingCast: alıcı ekle", "Ad", "Adres", "Port", "Tür",
 "Apple TV (kod)", "HomePod, Mac", "AirPlay 1", "AirPlay 1, parola", "Kaydet", "Tamam", "Tekrar|Tamam",
 "BoingCast hakkında", "BoingCast", "Bu Amiga", "Bağlantı", "Tuşlar, ARexx", "Kopyala", "Kapat",
 "Çalışan bir TCP/IP yığını yok.", "Alıcıya ulaşılamıyor.", "Alıcı bağlantıyı kapattı.",
 "Alıcı yanıt vermiyor.", "Alıcıdan beklenmeyen yanıt.",
 "Alıcı eşlemeyi reddetti. Aynı ağdaki herkes için AirPlay'e izin verin.",
 "Kod yanlıştı.", "Bu alıcı desteklenmeyen bir eşleme kullanıyor.",
 "Şifreleme denetimi başarısız oldu.", "Ağ, yayın için çok yavaş.",
 "Bu Amiga bu alıcı için çok yavaş.", "Yeterli bellek yok.",
 "Burada da çal", "eşzamanlı", "doğrudan", "Bu dosya çalınamıyor.", "Kod yalnızca kısa süre geçerlidir."])

here = os.path.dirname(__file__)
msgs = read_cd(os.path.join(here, "..", "locale", "BoingCast.cd"))
for lang, (cs, texts) in T.items():
    assert len(texts) == len(msgs), (lang, len(texts), len(msgs))
    out = ["## version $VER: BoingCast.catalog 1.0 (27.11.2026)", "## language %s" % lang,
           "## codeset %s" % cs, "; draft translation: to be read by a native speaker", ";"]
    for m, t in zip(msgs, texts):
        out += [m["name"], t, "; " + m["text"], ";"]
    fn = lang.replace("ç", "c").replace("ñ", "n").replace("ü", "u")
    open(os.path.join(here, "..", "locale", fn + ".ct"), "w", encoding="utf-8").write("\n".join(out) + "\n")
print("written", len(T))
