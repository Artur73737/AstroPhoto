# Controller OnStep LX200

Apri **Finestre → Telescopio LX200**. Il pannello flottante si apre al centro e resta spostabile. La tendina mostra le porte attualmente presenti in Windows e propone le USB per prime. Se colleghi OnStep a pannello aperto, usa **Aggiorna porte**. Seleziona la porta del controller e usa il baud configurato nel firmware. Il valore iniziale è 9600, come nel sorgente OnStepX incluso. Chiudi la connessione seriale nell'app di configurazione prima di aprirla qui.

## Profili di osservazione

Apri **Impostazioni → Setup**. Crea un profilo per ogni combinazione di luogo, telescopio e camera. Inserisci latitudine e longitudine in gradi decimali (nord ed est positivi), quota WGS84 in metri, focale effettiva e apertura in mm, passo dei pixel in µm e risoluzione nativa. **Salva e attiva** memorizza il profilo nel database SQLite in %LOCALAPPDATA%/AstroPhoto/setup.sqlite3 e lo ripristina all'avvio. **Duplica** permette di cambiare il luogo mantenendo l'ottica o viceversa. Sul telefono puoi selezionare un profilo salvato dalla scheda Telescopio.

Il profilo fornisce i valori iniziali per True North. Verifica comunque l'ora di scatto e la geometria. Finder usa il campo calcolato dall'ottica se il campo manuale è zero e considera ROI e binning della camera quando disponibili. Finder usa latitudine, longitudine e quota del profilo attivo. AstroPhoto non legge, confronta o modifica il sito di OnStep.

## Auto ASTAP

In **Impostazioni → Setup** scegli l’intervallo (1–1440 minuti) e la tolleranza (da 0,001° a meno di 5°). Il valore iniziale è 5 minuti e 0,05° (3 minuti d’arco). Sul telefono tocca i valori accanto all’interruttore per modificarli nel profilo attivo. Disattiva Auto ASTAP prima di modificare i parametri.

Seleziona il soggetto, puntalo e verifica che il tracking sia attivo. Accendi **Auto ASTAP** dal telecomando desktop o Android. Il PC attende l’intervallo, acquisisce una nuova foto e misura la distanza angolare del centro dal bersaglio. Entro la soglia non invia comandi di movimento. Oltre la soglia calcola la correzione e usa impulsi direzionali, con una nuova verifica dopo ogni correzione e fino a cinque foto complessive. Il controllo automatico non effettua Sync. Una correzione oltre 5° o un errore interrompe il ciclo.

La scadenza slitta se la camera è occupata da una sequenza, una registrazione, uno stack o un altro solve. Il conto alla rovescia riparte a verifica completata. Il ciclo continua anche con pannello chiuso o telefono scollegato. Per fermarlo usa il toggle o STOP. Una manovra manuale, lo spegnimento del tracking o la disconnessione della montatura lo disattivano. Dopo il riavvio è spento.

Trascina la barra del titolo del telecomando per portarlo fuori dalla finestra principale o su un altro monitor.

## Controlli

- Il pad circolare ha N in alto, S in basso, W a sinistra ed E a destra. NE, NW, SE e SW comandano entrambi gli assi. La pressione avvia il movimento continuo. Il rilascio, l’uscita dal pulsante sul PC o la perdita del focus desktop lo arrestano.
- Con tracking spento, **Sync** sincronizza le coordinate attuali e attiva l'inseguimento. Con tracking attivo, il tasto centrale lo disattiva senza ripetere Sync. Lo stato visualizzato è quello riletto da OnStep. Sync da solo non misura un errore rispetto al cielo.
- **Catalogo** permette di scegliere un bersaglio per nome, Messier, NGC, IC, HIP, HD, HR o alias. **Coordinate** accetta RA e Dec J2000 in gradi. La selezione lascia ferma la montatura.
- **GoTo** punta al bersaglio selezionato.
- **Finder** misura il campo attuale e centra il bersaglio selezionato. Specifica il campo verticale in gradi oppure usa zero per l’ottica della scheda Plate solve. La fotocamera e ASTAP devono essere pronti.
- **STOP** interrompe il ciclo e invia l'abort LX200. Uno scatto già iniziato può terminare nella fotocamera.

Il pannello mostra stato e puntamento letti da OnStep alla connessione, dopo i comandi e periodicamente mentre è aperto. Prima di un movimento controlla lo stato corrente. Prima di eseguire GoTo o Sync rilegge le coordinate del bersaglio inviate. Dopo Sync verifica anche il puntamento effettivo. STOP invia prima l'arresto e interroga lo stato subito dopo.

La telemetria include coordinate, tracking, stato di movimento e frequenze dei due assi in passi al secondo. L'interfaccia conserva l'ultimo campione valido durante le letture e lo segnala quando è vecchio.

La tendina delle frecce offre la velocità attiva e i preset temporanei R3–R9. AstroPhoto legge la velocità GoTo configurata e usa quel valore per mostrare i limiti dei preset. Quando premi una freccia con un preset temporaneo, AstroPhoto lo verifica sul firmware, avvia il movimento manuale e invia l'arresto direzionale al rilascio. I preset R0–R2 non vengono scritti perché il firmware può salvarli nella memoria della montatura.

## Lettura del tracking

La RA è indicata in gradi. A inseguimento spento la rotazione terrestre fa aumentare la RA di circa 15,04° all’ora. Il controller visualizza la frequenza di riferimento OnStep letta con `:GT#`. Il valore siderale nominale è 60,16427 Hz. Vicino al polo, per piccoli spostamenti, la componente sul cielo è la variazione della RA moltiplicata per il coseno della declinazione. La posizione riportata dal firmware non misura il moto delle stelle sul sensore.

## Sequenza del Finder

Usa GoTo per il puntamento iniziale. Per Finder e Auto ASTAP, con montatura equatoriale e tracking attivo, conferma che al polo il lato lungo del sensore era parallelo al suolo e che la camera è rimasta solidale al telescopio. La posa in piano riguarda il rollio al polo. L’asse ottico resta diretto verso il polo. La soluzione WCS di ogni foto determina l’orientamento attuale. Se ruoti la camera, togli la conferma e ripeti la verifica.

AstroPhoto legge il frame e l’ora UT1 di OnStep. Per le conversioni che richiedono un sito, seleziona un profilo in Impostazioni → Setup. Una differenza superiore a dieci secondi rispetto all'UTC del PC interrompe l'operazione e richiede di verificare l'orologio nella configurazione originale. La conversione J2000 usa ERFA. Per il frame observed, la rifrazione è stimata con atmosfera standard.

Il controller attende una finestra di quiete e richiede uno scatto. La scheda Plate solve proietta il bersaglio in magenta sulla nuova immagine. Il ciclo confronta il centro WCS con il soggetto, calcola una correzione sferica e ripete misura e correzione. La soglia del profilo decide quando intervenire in automatico. Una volta iniziata la correzione, la tolleranza è un millesimo del campo verticale, limitata fra 0,0002° e 0,001°. Il software invia impulsi relativi LX200 MG, misura gli incrementi di RA e Dec, adatta la durata degli impulsi e ripristina la velocità manuale. Un impulso dura al massimo quattro secondi. Alla velocità di guida siderale una correzione di 1° su un asse richiede circa quattro minuti. Spostamenti RA oltre 10°, errore in aumento, asse fermo o verso incoerente interrompono la correzione. Il ciclo si ferma dopo cinque acquisizioni o davanti a una correzione oltre 5°. Il Sync finale usa il centro misurato e viene inviato solo al raggiungimento della tolleranza.

**Setup della montatura.** Usa l'app nativa per sito, orario, parametri motore, calibrazione, limiti, Home e Park. I comandi di AstroPhoto leggono la configurazione e agiscono su bersaglio, movimento e posizione corrente. AstroPhoto verifica lo stato dell'allineamento nativo prima del Sync. La gestione di eventuale memoria della posizione corrente dipende dal firmware.

## Verifica su banco

La suite `astro_telescope_tests` simula il dialogo seriale, le risposte errate, il timeout, l’uso del sito salvato nell’app, il passaggio attraverso RA 0°, la convergenza con seconda cattura e l'arresto senza Sync in caso di mancata convergenza. Il test `ZwoWorkspace.MountCaptureSolvesOnlyItsOwnExposure` accetta un'immagine di riferimento in `ASTRO_MOUNT_SIMULATED_EXPOSURE` e la usa come esposizione simulata attraverso il plate solver desktop.

Il catalogo comprende 14.034 record OpenNGC, inclusi i 110 Messier e l'addendum, più 119.625 stelle HYG v4.1. Le coordinate sono fisse J2000. I sette record privi di coordinate restano consultabili. Origine e licenza dei dati sono nel [file di attribuzione](../licenses/telescope-catalog/NOTICE.md).

## AstroPhoto Remote per Android

Collega il telefono ad AstroPhoto sul PC. Scorri il selettore in basso fino a **Telescopio**, subito dopo **Stack**. Se la montatura è disconnessa, scegli la porta COM del PC e premi **Connetti OnStep**. Il pulsante **Catalogo · Scegli soggetto** è sotto il pad e apre lo stesso catalogo del desktop. RA, Dec, stato, frequenze dei motori e preset arrivano dal PC.

Per spostare la montatura tieni premuta una direzione. Il PC avvia il movimento una volta tramite LX200 e invia il comando di arresto direzionale al rilascio. Se non arrivano rinnovi entro 700 ms, il PC arresta la direzione anche se il telefono ha perso la connessione. **Sync** usa le coordinate correnti. **Finder** usa la fotocamera e il plate solver del PC.
