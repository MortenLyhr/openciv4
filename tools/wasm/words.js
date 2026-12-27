// The page's words in the game's five languages, by the English ones; %s is a name or a number. The language is the game's own choice
// (oc4Language: CivilizationIV.ini's numbers, kept there by the game, Utility.cpp), before that the browser's.
const oc4Words = {
	names: ['English', 'Français', 'Deutsch', 'Italiano', 'Español'],
	codes: ['en', 'fr', 'de', 'it', 'es'],
	now: 0,

	find() {
		const kept = localStorage.getItem('oc4Language'), at = navigator.languages?.map(l => this.codes.indexOf(l.slice(0, 2).toLowerCase())).find(i => i >= 0);
		this.now = kept !== null && this.codes[kept] ? Number(kept) : at ?? 0;
		document.documentElement.lang = this.codes[this.now];
		return this.now;
	},

	choose(number) {
		localStorage.setItem('oc4Language', number);
		this.find();
	},

	// A finished English text in the language chosen: one without its words here stays as it is.
	say(text) {
		if (!this.now || !text)
			return text;
		this.patterns ??= this.all.map(line => [new RegExp('^' + line[0].split('%s').map(p => p.replace(/[.*+?^${}()|[\]\\]/g, '\\$&')).join('(.+?)') + '$'), line]);
		for (const [pattern, line] of this.patterns) {
			const found = pattern.exec(text);
			if (found) {
				let i = 0;
				return line[this.now].replace(/%s/g, () => this.say(found[++i]));
			}
		}
		return text;
	},

	// The page's own lines: elements with data-say. [words](name) in one is a link, to one of the page's addresses (front.js).
	fill(root, links) {
		for (const element of root.querySelectorAll('[data-say]')) {
			const english = element.dataset.say ||= element.textContent.trim().replace(/\s+/g, ' ');
			element.replaceChildren(...this.say(english).split(/(\[[^\]]*\]\(\w+\))/).map(part => {
				const [, words, name] = /^\[([^\]]*)\]\((\w+)\)$/.exec(part) ?? [];
				if (!name)
					return part;
				const link = document.createElement('a');
				Object.assign(link, { href: links[name], textContent: words, target: '_blank', rel: 'noopener' });
				return link;
			}));
		}
	},

	all: [
		// the notice of a new version (notice.js)
		['OpenCiv4 %s is out', 'OpenCiv4 %s est sorti', 'OpenCiv4 %s ist da', 'È uscito OpenCiv4 %s', 'Ha salido OpenCiv4 %s'],
		['%s is out', '%s est sorti', '%s ist da', 'È uscito %s', 'Ha salido %s'],
		['You have %s.', 'Tu as la %s.', 'Du hast %s.', 'Hai la %s.', 'Tienes la %s.'],
		['Update now', 'Mettre à jour', 'Jetzt aktualisieren', 'Aggiorna ora', 'Actualizar ahora'],
		['Later', 'Plus tard', 'Später', 'Più tardi', 'Más tarde'],
		['Remind me in the menu', 'Me le rappeler dans le menu', 'Im Menü erinnern', 'Ricordamelo nel menu', 'Recordármelo en el menú'],
		['Fold', 'Replier', 'Einklappen', 'Riduci', 'Plegar'],
		['Cancel', 'Annuler', 'Abbrechen', 'Annulla', 'Cancelar'],
		['Save your game first?', 'Sauvegarder d’abord ta partie ?', 'Zuerst das Spiel speichern?', 'Salvare prima la partita?', '¿Guardar antes la partida?'],
		['Save and update', 'Sauvegarder et mettre à jour', 'Speichern und aktualisieren', 'Salva e aggiorna', 'Guardar y actualizar'],
		['Update without saving', 'Mettre à jour sans sauvegarder', 'Ohne Speichern aktualisieren', 'Aggiorna senza salvare', 'Actualizar sin guardar'],
		['Without saving, what you played since the last save is lost.', 'Sans sauvegarde, ce que tu as joué depuis la dernière est perdu.', 'Ohne Speichern geht verloren, was du seit dem letzten Speichern gespielt hast.', 'Senza salvare, perdi ciò che hai giocato dall’ultimo salvataggio.', 'Sin guardar, se pierde lo que has jugado desde la última vez que guardaste.'],
		['Multiplayer games begun before go on with the version they need.', 'Les parties multijoueur déjà commencées continuent avec la version qu’il leur faut.', 'Mehrspielerspiele, die schon laufen, gehen mit der Version weiter, die sie brauchen.', 'Le partite multigiocatore già iniziate continuano con la versione che serve loro.', 'Las partidas multijugador ya empezadas siguen con la versión que necesitan.'],
		['This game needs OpenCiv4 %s. Your main menu stays with %s.', 'Cette partie a besoin d’OpenCiv4 %s. Ton menu principal reste avec %s.', 'Dieses Spiel braucht OpenCiv4 %s. Dein Hauptmenü bleibt bei %s.', 'Questa partita ha bisogno di OpenCiv4 %s. Il menu principale resta con %s.', 'Esta partida necesita OpenCiv4 %s. Tu menú principal sigue con %s.'],
		['This game needs OpenCiv4 %s, which is not on this site any more.', 'Cette partie a besoin d’OpenCiv4 %s, qui n’est plus sur ce site.', 'Dieses Spiel braucht OpenCiv4 %s, das es auf dieser Seite nicht mehr gibt.', 'Questa partita ha bisogno di OpenCiv4 %s, che non è più su questo sito.', 'Esta partida necesita OpenCiv4 %s, que ya no está en este sitio.'],
		['openciv4.org cannot be reached right now. Try again later.', 'openciv4.org n’est pas joignable pour le moment. Réessaie plus tard.', 'openciv4.org ist gerade nicht erreichbar. Versuche es später noch einmal.', 'openciv4.org non è raggiungibile al momento. Riprova più tardi.', 'Ahora mismo no se puede acceder a openciv4.org. Inténtalo más tarde.'],
		['This game goes on as it is. Update when you are back in the menu.', 'Cette partie continue telle quelle. Mets à jour quand tu seras de retour dans le menu.', 'Dieses Spiel geht unverändert weiter. Aktualisiere, wenn du wieder im Menü bist.', 'Questa partita continua così com’è. Aggiorna quando torni al menu.', 'Esta partida sigue tal como está. Actualiza cuando vuelvas al menú.'],
		['Asking for OpenCiv4 %s…', 'Recherche d’OpenCiv4 %s…', 'OpenCiv4 %s wird gesucht…', 'Ricerca di OpenCiv4 %s…', 'Buscando OpenCiv4 %s…'],
		['Your game is being saved…', 'Ta partie est en cours de sauvegarde…', 'Dein Spiel wird gespeichert…', 'Salvataggio della partita…', 'Guardando tu partida…'],
		['Loading OpenCiv4 %s…', 'Chargement d’OpenCiv4 %s…', 'OpenCiv4 %s wird geladen…', 'Caricamento di OpenCiv4 %s…', 'Cargando OpenCiv4 %s…'],
		['OpenCiv4 %s is not quite there yet. Play on, and try again in a few minutes.', 'OpenCiv4 %s n’est pas encore tout à fait là. Continue à jouer et réessaie dans quelques minutes.', 'OpenCiv4 %s ist noch nicht ganz da. Spiel weiter und versuche es in ein paar Minuten noch einmal.', 'OpenCiv4 %s non è ancora del tutto disponibile. Continua a giocare e riprova tra qualche minuto.', 'OpenCiv4 %s aún no está del todo disponible. Sigue jugando y vuelve a intentarlo en unos minutos.'],
		['openciv4.org cannot be reached right now. Play on, and try later.', 'openciv4.org n’est pas joignable pour le moment. Continue à jouer et réessaie plus tard.', 'openciv4.org ist gerade nicht erreichbar. Spiel weiter und versuche es später.', 'openciv4.org non è raggiungibile al momento. Continua a giocare e riprova più tardi.', 'Ahora mismo no se puede acceder a openciv4.org. Sigue jugando e inténtalo más tarde.'],
		['The game could not be saved, so nothing was updated.', 'La partie n’a pas pu être sauvegardée, donc rien n’a été mis à jour.', 'Das Spiel konnte nicht gespeichert werden, darum wurde nichts aktualisiert.', 'Non è stato possibile salvare la partita, quindi nulla è stato aggiornato.', 'No se pudo guardar la partida, así que no se actualizó nada.'],
		['The menu and the game tell you when a new version is out. A game you play alone can be saved, and goes on in the new version.', 'Le menu et le jeu te disent quand une nouvelle version est sortie. Une partie en solo peut être sauvegardée et continue dans la nouvelle version.', 'Das Menü und das Spiel sagen dir, wenn es eine neue Version gibt. Ein Spiel, das du allein spielst, kann gespeichert werden und geht in der neuen Version weiter.', 'Il menu e il gioco ti dicono quando esce una nuova versione. Una partita in solitario può essere salvata e continua nella nuova versione.', 'El menú y el juego te avisan cuando sale una nueva versión. Una partida en solitario se puede guardar y continúa en la nueva versión.'],
		['The game, the mods and Blue Marble always come from one and the same version.', 'Le jeu, les mods et Blue Marble viennent toujours d’une seule et même version.', 'Das Spiel, die Mods und Blue Marble kommen immer aus ein und derselben Version.', 'Il gioco, le mod e Blue Marble provengono sempre dalla stessa versione.', 'El juego, los mods y Blue Marble vienen siempre de una misma versión.'],
		// the menu
		['Play', 'Jouer', 'Spielen', 'Gioca', 'Jugar'],
		['Join the game', 'Rejoindre la partie', 'Dem Spiel beitreten', 'Entra nella partita', 'Unirse a la partida'],
		['Main menu', 'Menu principal', 'Hauptmenü', 'Menu principale', 'Menú principal'],
		['Saved games', 'Sauvegardes', 'Spielstände', 'Partite salvate', 'Partidas guardadas'],
		['Language', 'Langue', 'Sprache', 'Lingua', 'Idioma'],
		['What is new', 'Nouveautés', 'Neuigkeiten', 'Novità', 'Novedades'],
		['The first version with a number. You see it here and in the corner of the main menu.', "La première version avec un numéro. Tu le vois ici et dans le coin du menu principal.",
			'Die erste Version mit einer Nummer. Du siehst sie hier und in der Ecke des Hauptmenüs.', "La prima versione con un numero. Lo vedi qui e nell'angolo del menu principale.",
			'La primera versión con número. Lo ves aquí y en la esquina del menú principal.'],
		['The main menu stands in the middle of the screen, and its title is whole.', "Le menu principal est au milieu de l'écran, et son titre est entier.",
			'Das Hauptmenü steht in der Mitte des Bildschirms, und sein Titel ist ganz zu sehen.', 'Il menu principale è al centro dello schermo e il titolo si vede per intero.',
			'El menú principal está en el centro de la pantalla y su título se ve entero.'],
		['Watching the AI play: round Play and Pause buttons beside the End Turn button, which plays one turn.',
			"Regarder jouer l'IA : des boutons ronds Lecture et Pause à côté du bouton de fin de tour, qui joue un tour.",
			'Der KI beim Spielen zusehen: runde Knöpfe für Abspielen und Pause neben dem Knopf „Runde beenden“, der eine Runde spielt.',
			"Guardare giocare l'IA: pulsanti rotondi Avvia e Pausa accanto al pulsante di fine turno, che gioca un turno.",
			'Ver jugar a la IA: botones redondos de reproducir y pausa junto al botón de fin de turno, que juega un turno.'],
		['A page you left open keeps working when a new version comes, with its own files.', "Une page laissée ouverte continue de marcher quand une nouvelle version sort, avec ses propres fichiers.",
			'Eine offen gelassene Seite läuft weiter, wenn eine neue Version kommt, mit ihren eigenen Dateien.', 'Una pagina lasciata aperta continua a funzionare quando esce una nuova versione, con i suoi file.',
			'Una página que dejaste abierta sigue funcionando cuando sale una versión nueva, con sus propios archivos.'],
		['The main menu tells you when a new version is out. Click the line to load it.', 'Le menu principal te dit quand une nouvelle version est sortie. Clique sur la ligne pour la charger.',
			'Das Hauptmenü sagt dir, wenn eine neue Version da ist. Klick auf die Zeile, um sie zu laden.', 'Il menu principale ti avvisa quando esce una nuova versione. Fai clic sulla riga per caricarla.',
			'El menú principal te avisa cuando sale una versión nueva. Haz clic en la línea para cargarla.'],
		['Credits', 'Crédits', 'Mitwirkende', 'Riconoscimenti', 'Créditos'],
		['Go back', 'Retour', 'Zurück', 'Indietro', 'Volver'],
		['OpenCiv4 is the work of [bssth](engine) and everyone who helps. Thank you!', "OpenCiv4 est l'œuvre de [bssth](engine) et de tous ceux qui aident. Merci !",
			'OpenCiv4 ist das Werk von [bssth](engine) und allen, die mithelfen. Danke!', "OpenCiv4 è opera di [bssth](engine) e di tutti quelli che aiutano. Grazie!",
			'OpenCiv4 es obra de [bssth](engine) y de todos los que ayudan. ¡Gracias!'],
		// the first visit
		['Beyond the Sword in your browser, alone or with friends. You need your own copy of the game.', 'Beyond the Sword dans ton navigateur, seul ou entre amis. Il te faut ton propre exemplaire du jeu.',
			'Beyond the Sword in deinem Browser, allein oder mit Freunden. Du brauchst dein eigenes Exemplar des Spiels.', 'Beyond the Sword nel tuo browser, da solo o con gli amici. Ti serve la tua copia del gioco.',
			'Beyond the Sword en tu navegador, a solas o con amigos. Necesitas tu propia copia del juego.'],
		['Ready: its files are in this browser, and are sent nowhere.', 'Prêt : ses fichiers sont dans ce navigateur et ne sont envoyés nulle part.', 'Bereit: Die Dateien sind in diesem Browser und werden nirgendwohin gesendet.',
			'Pronto: i suoi file sono in questo browser e non vengono inviati da nessuna parte.', 'Listo: sus archivos están en este navegador y no se envían a ninguna parte.'],
		['Ready, but without the movies. Choose the folder again to add them (0.4 GB more).', 'Prêt, mais sans les films. Choisis à nouveau le dossier pour les ajouter (0,4 Go de plus).',
			'Bereit, aber ohne die Filme. Wähle den Ordner noch einmal, um sie hinzuzufügen (0,4 GB mehr).', 'Pronto, ma senza i filmati. Scegli di nuovo la cartella per aggiungerli (altri 0,4 GB).',
			'Listo, pero sin los vídeos. Elige otra vez la carpeta para añadirlos (0,4 GB más).'],
		['Choose the folder the game is installed in. Its files are copied into this browser once (about 3 GB), and are sent nowhere.', 'Choisis le dossier où le jeu est installé. Ses fichiers sont copiés une fois dans ce navigateur (environ 3 Go) et ne sont envoyés nulle part.',
			'Wähle den Ordner, in dem das Spiel installiert ist. Die Dateien werden einmal in diesen Browser kopiert (etwa 3 GB) und nirgendwohin gesendet.', 'Scegli la cartella in cui è installato il gioco. I file vengono copiati una volta in questo browser (circa 3 GB) e non vengono inviati da nessuna parte.',
			'Elige la carpeta donde está instalado el juego. Sus archivos se copian una vez en este navegador (unos 3 GB) y no se envían a ninguna parte.'],
		['No copy yet? The Complete Edition is at [Steam](steam) and at [GOG](gog).', "Pas encore le jeu ? L'édition complète est sur [Steam](steam) et sur [GOG](gog).", 'Noch kein Exemplar? Die Complete Edition gibt es bei [Steam](steam) und bei [GOG](gog).',
			'Non hai ancora il gioco? La Complete Edition è su [Steam](steam) e su [GOG](gog).', '¿Aún no tienes el juego? La Complete Edition está en [Steam](steam) y en [GOG](gog).'],
		// the guide to the folder
		['Which folder?', 'Quel dossier ?', 'Welcher Ordner?', 'Quale cartella?', '¿Qué carpeta?'],
		['this one', 'celui-ci', 'dieser hier', 'questa', 'esta'],
		['Copy', 'Copier', 'Kopieren', 'Copia', 'Copiar'],
		['Copied', 'Copié', 'Kopiert', 'Copiato', 'Copiado'],
		['Get [the Complete Edition at Steam](steam), and install “Beyond the Sword” from your library: the whole game is in its folder.', "Prends [l'édition complète sur Steam](steam) et installe « Beyond the Sword » depuis ta bibliothèque : tout le jeu est dans son dossier.",
			'Hol dir [die Complete Edition bei Steam](steam) und installiere „Beyond the Sword“ aus deiner Bibliothek: In seinem Ordner ist das ganze Spiel.', 'Prendi [la Complete Edition su Steam](steam) e installa “Beyond the Sword” dalla tua libreria: nella sua cartella c’è tutto il gioco.',
			'Consigue [la Complete Edition en Steam](steam) e instala «Beyond the Sword» desde tu biblioteca: en su carpeta está el juego entero.'],
		['To find the folder, right-click “Beyond the Sword” in your library, then Manage, then Browse local files.', 'Pour trouver le dossier, fais un clic droit sur « Beyond the Sword » dans ta bibliothèque, puis Gérer, puis Parcourir les fichiers locaux.',
			'Um den Ordner zu finden, klicke in deiner Bibliothek mit der rechten Maustaste auf „Beyond the Sword“, dann Verwalten, dann Lokale Dateien durchsuchen.', 'Per trovare la cartella, fai clic destro su “Beyond the Sword” nella tua libreria, poi Gestisci, poi Sfoglia i file locali.',
			'Para encontrar la carpeta, haz clic derecho en «Beyond the Sword» en tu biblioteca, luego Administrar y luego Ver archivos locales.'],
		['Choose that folder here. It is usually this one, and you can paste it into the window that opens:', "Choisis ce dossier ici. C'est en général celui-ci, et tu peux le coller dans la fenêtre qui s'ouvre :", 'Wähle diesen Ordner hier. Meistens ist es dieser, und du kannst ihn in das Fenster einfügen, das sich öffnet:',
			'Scegli qui quella cartella. Di solito è questa, e puoi incollarla nella finestra che si apre:', 'Elige aquí esa carpeta. Suele ser esta, y puedes pegarla en la ventana que se abre:'],
		['Get [the Complete Edition at GOG](gog), and install it.', "Prends [l'édition complète sur GOG](gog) et installe-la.", 'Hol dir [die Complete Edition bei GOG](gog) und installiere sie.', 'Prendi [la Complete Edition su GOG](gog) e installala.', 'Consigue [la Complete Edition en GOG](gog) e instálala.'],
		['Choose the folder “Civ4” here. It is inside “Civilization IV Complete”, usually at this place, and you can paste it into the window that opens:', "Choisis ici le dossier « Civ4 ». Il est dans « Civilization IV Complete », en général à cet endroit, et tu peux le coller dans la fenêtre qui s'ouvre :",
			'Wähle hier den Ordner „Civ4“. Er ist in „Civilization IV Complete“, meistens an dieser Stelle, und du kannst ihn in das Fenster einfügen, das sich öffnet:', 'Scegli qui la cartella “Civ4”. È dentro “Civilization IV Complete”, di solito in questo posto, e puoi incollarla nella finestra che si apre:',
			'Elige aquí la carpeta «Civ4». Está dentro de «Civilization IV Complete», normalmente en este lugar, y puedes pegarla en la ventana que se abre:'],
		['A Mac needs the files of the Windows version. Steam on a Mac lists the game, but downloaded none of them when we tried.', "Un Mac a besoin des fichiers de la version Windows. Steam sur Mac affiche le jeu, mais n'en a téléchargé aucun quand nous avons essayé.",
			'Ein Mac braucht die Dateien der Windows-Version. Steam auf dem Mac zeigt das Spiel an, hat bei unserem Versuch aber keine davon heruntergeladen.', 'Un Mac ha bisogno dei file della versione Windows. Steam su Mac mostra il gioco, ma quando abbiamo provato non ne ha scaricato nessuno.',
			'Un Mac necesita los archivos de la versión de Windows. Steam en Mac muestra el juego, pero no descargó ninguno cuando lo probamos.'],
		["Copy the game's folder over from a Windows computer. Or get [the Complete Edition at GOG](gog), download its offline installer for Windows, and unpack it in Terminal with [innoextract](innoextract):",
			"Copie le dossier du jeu depuis un ordinateur Windows. Ou prends [l'édition complète sur GOG](gog), télécharge son installateur hors ligne pour Windows et extrais-le dans le Terminal avec [innoextract](innoextract) :",
			'Kopiere den Ordner des Spiels von einem Windows-Computer. Oder hol dir [die Complete Edition bei GOG](gog), lade das Offline-Installationsprogramm für Windows herunter und entpacke es im Terminal mit [innoextract](innoextract):',
			'Copia la cartella del gioco da un computer Windows. Oppure prendi [la Complete Edition su GOG](gog), scarica il programma di installazione offline per Windows ed estrailo nel Terminale con [innoextract](innoextract):',
			'Copia la carpeta del juego desde un ordenador con Windows. O consigue [la Complete Edition en GOG](gog), descarga su instalador sin conexión para Windows y extráelo en Terminal con [innoextract](innoextract):'],
		['Choose the folder “Civ4” here. In the window that opens, Cmd+Shift+G lets you paste a path.', "Choisis ici le dossier « Civ4 ». Dans la fenêtre qui s'ouvre, Cmd+Maj+G permet de coller un chemin.", 'Wähle hier den Ordner „Civ4“. In dem Fenster, das sich öffnet, kannst du mit Cmd+Umschalt+G einen Pfad einfügen.',
			'Scegli qui la cartella “Civ4”. Nella finestra che si apre, Cmd+Maiusc+G permette di incollare un percorso.', 'Elige aquí la carpeta «Civ4». En la ventana que se abre, Cmd+Mayús+G permite pegar una ruta.'],
		['Any other copy works too: the right folder has Assets, Warlords and Beyond the Sword in it.', 'Tout autre exemplaire marche aussi : le bon dossier contient Assets, Warlords et Beyond the Sword.', 'Jedes andere Exemplar geht auch: Im richtigen Ordner sind Assets, Warlords und Beyond the Sword.',
			'Va bene anche qualsiasi altra copia: la cartella giusta contiene Assets, Warlords e Beyond the Sword.', 'Cualquier otra copia también sirve: la carpeta correcta contiene Assets, Warlords y Beyond the Sword.'],
		['Your browser may ask whether to upload the files to this site. Say yes: they are only copied into this browser, and none leaves your computer.', "Ton navigateur peut demander s'il faut importer les fichiers sur ce site. Dis oui : ils sont seulement copiés dans ce navigateur, et aucun ne quitte ton ordinateur.",
			'Dein Browser fragt vielleicht, ob die Dateien auf diese Website hochgeladen werden sollen. Sag ja: Sie werden nur in diesen Browser kopiert, und keine verlässt deinen Computer.', 'Il browser potrebbe chiedere se caricare i file su questo sito. Rispondi di sì: vengono solo copiati in questo browser e nessuno lascia il tuo computer.',
			'Tu navegador puede preguntar si quieres subir los archivos a este sitio. Di que sí: solo se copian en este navegador y ninguno sale de tu ordenador.'],
		['You can get the Complete Edition at [Steam](steam) and at [GOG](gog).', "L'édition complète est disponible sur [Steam](steam) et sur [GOG](gog).", 'Die Complete Edition gibt es bei [Steam](steam) und bei [GOG](gog).', 'La Complete Edition è disponibile su [Steam](steam) e su [GOG](gog).', 'La Complete Edition está disponible en [Steam](steam) y en [GOG](gog).'],
		["Choose the game's folder…", 'Choisir le dossier du jeu…', 'Ordner des Spiels wählen…', 'Scegli la cartella del gioco…', 'Elegir la carpeta del juego…'],
		['Choose it again…', 'Le choisir à nouveau…', 'Noch einmal wählen…', 'Sceglila di nuovo…', 'Elegirla otra vez…'],
		['You chose “%s” with %s files. That is not it: Assets, Warlords/Assets and Beyond the Sword/Assets are not all in it.', "Tu as choisi « %s » avec %s fichiers. Ce n'est pas le bon : Assets, Warlords/Assets et Beyond the Sword/Assets n'y sont pas tous.",
			'Du hast „%s“ mit %s Dateien gewählt. Das ist nicht der richtige: Assets, Warlords/Assets und Beyond the Sword/Assets sind nicht alle darin.', 'Hai scelto “%s” con %s file. Non è quella giusta: non contiene Assets, Warlords/Assets e Beyond the Sword/Assets.',
			'Has elegido “%s” con %s archivos. No es esa: no están dentro Assets, Warlords/Assets y Beyond the Sword/Assets.'],
		['Reading the folder…', 'Lecture du dossier…', 'Der Ordner wird gelesen…', 'Lettura della cartella…', 'Leyendo la carpeta…'],
		['Reading the folder: %s of %s files', 'Lecture du dossier : %s sur %s fichiers', 'Der Ordner wird gelesen: %s von %s Dateien', 'Lettura della cartella: %s di %s file', 'Leyendo la carpeta: %s de %s archivos'],
		["Copying the game's files: %s of %s GB", 'Copie des fichiers du jeu : %s sur %s Go', 'Die Dateien des Spiels werden kopiert: %s von %s GB', 'Copia dei file del gioco: %s di %s GB', 'Copiando los archivos del juego: %s de %s GB'],
		['Storing the files…', 'Enregistrement des fichiers…', 'Die Dateien werden gespeichert…', 'Salvataggio dei file…', 'Guardando los archivos…'],
		["The game's files could not be copied: %s.", "Les fichiers du jeu n'ont pas pu être copiés : %s.", 'Die Dateien des Spiels konnten nicht kopiert werden: %s.', 'Impossibile copiare i file del gioco: %s.', 'No se pudieron copiar los archivos del juego: %s.'],
		['This browser cannot show the game: it has no WebGPU. The newest Edge or Chrome on a computer can.', "Ce navigateur ne peut pas afficher le jeu : il n'a pas WebGPU. La dernière version d'Edge ou de Chrome sur un ordinateur le peut.",
			'Dieser Browser kann das Spiel nicht zeigen: Er hat kein WebGPU. Das neueste Edge oder Chrome auf einem Computer kann es.', 'Questo browser non può mostrare il gioco: non ha WebGPU. L’ultimo Edge o Chrome su un computer può.',
			'Este navegador no puede mostrar el juego: no tiene WebGPU. El Edge o Chrome más reciente en un ordenador sí puede.'],
		['This browser is too old for the game, or cannot run it. The newest Edge or Chrome can.', "Ce navigateur est trop ancien pour le jeu, ou ne peut pas le lancer. La dernière version d'Edge ou de Chrome le peut.",
			'Dieser Browser ist zu alt für das Spiel oder kann es nicht ausführen. Das neueste Edge oder Chrome kann es.', 'Questo browser è troppo vecchio per il gioco o non può eseguirlo. L’ultimo Edge o Chrome può.',
			'Este navegador es demasiado antiguo para el juego o no puede ejecutarlo. El Edge o Chrome más reciente sí.'],
		['This browser does not let the page use threads.', "Ce navigateur ne laisse pas la page utiliser plusieurs fils d'exécution.", 'Dieser Browser lässt die Seite keine Threads benutzen.', 'Questo browser non permette alla pagina di usare i thread.', 'Este navegador no deja que la página use hilos.'],
		// the saves
		['Your saves folder: %s ', 'Ton dossier de sauvegardes : %s ', 'Dein Ordner für Spielstände: %s ', 'La tua cartella dei salvataggi: %s ', 'Tu carpeta de partidas: %s '],
		['Saved games are shared with your folder. ', 'Les parties sauvegardées sont partagées avec ton dossier. ', 'Die Spielstände werden mit deinem Ordner geteilt. ', 'Le partite salvate sono condivise con la tua cartella. ', 'Las partidas guardadas se comparten con tu carpeta. '],
		['Your saves folder needs your yes again. ', 'Ton dossier de sauvegardes a de nouveau besoin de ton accord. ', 'Dein Ordner für Spielstände braucht noch einmal dein Ja. ', 'La tua cartella dei salvataggi ha di nuovo bisogno del tuo sì. ', 'Tu carpeta de partidas necesita otra vez tu permiso. '],
		['Share saved games with the normal game: choose its folder "%s" in your Documents. ', 'Partage les parties avec le jeu normal : choisis son dossier « %s » dans tes Documents. ', 'Teile die Spielstände mit dem normalen Spiel: Wähle seinen Ordner „%s“ in deinen Dokumenten. ',
			'Condividi le partite con il gioco normale: scegli la sua cartella "%s" nei tuoi Documenti. ', 'Comparte las partidas con el juego normal: elige su carpeta "%s" en tus Documentos. '],
		['Allow', 'Autoriser', 'Erlauben', 'Consenti', 'Permitir'],
		['Another saves folder…', 'Un autre dossier…', 'Ein anderer Ordner…', "Un'altra cartella…", 'Otra carpeta…'],
		['Choose the saves folder…', 'Choisir le dossier des sauvegardes…', 'Ordner für Spielstände wählen…', 'Scegli la cartella dei salvataggi…', 'Elegir la carpeta de partidas…'],
		['That is the folder of the game itself. The saved games are in another one, called "My Games". ', 'C\'est le dossier du jeu lui-même. Les sauvegardes sont dans un autre, nommé « My Games ». ', 'Das ist der Ordner des Spiels selbst. Die Spielstände sind in einem anderen, er heißt „My Games“. ',
			'Questa è la cartella del gioco stesso. Le partite salvate sono in un\'altra, chiamata "My Games". ', 'Esa es la carpeta del propio juego. Las partidas están en otra, llamada "My Games". '],
		['That folder has no "Beyond the Sword" in it: choose the one called "My Games". ', 'Ce dossier ne contient pas « Beyond the Sword » : choisis celui nommé « My Games ». ', 'In diesem Ordner ist kein „Beyond the Sword“: Wähle den, der „My Games“ heißt. ',
			'Quella cartella non contiene "Beyond the Sword": scegli quella chiamata "My Games". ', 'Esa carpeta no contiene "Beyond the Sword": elige la llamada "My Games". '],
		['They stay in this browser: it cannot share a folder of yours with the page (Edge and Chrome can). Load Game in the main menu can download them (its button Files), and a server you sign in to keeps them too.',
			"Elles restent dans ce navigateur : il ne peut pas partager un de tes dossiers avec la page (Edge et Chrome le peuvent). « Charger » dans le menu principal peut les télécharger (bouton Fichiers), et un serveur où tu te connectes les garde aussi.",
			'Sie bleiben in diesem Browser: Er kann keinen deiner Ordner mit der Seite teilen (Edge und Chrome können es). „Spiel laden“ im Hauptmenü kann sie herunterladen (Knopf Dateien), und ein Server, bei dem du dich anmeldest, bewahrt sie auch auf.',
			'Restano in questo browser: non può condividere una tua cartella con la pagina (Edge e Chrome possono). "Carica partita" nel menu principale può scaricarle (pulsante File), e le conserva anche un server a cui accedi.',
			'Se quedan en este navegador: no puede compartir una carpeta tuya con la página (Edge y Chrome sí). «Cargar partida» en el menú principal puede descargarlas (botón Archivos), y un servidor en el que inicies sesión también las guarda.'],
		// between two programs
		['Starting OpenCiv4', "Démarrage d'OpenCiv4", 'OpenCiv4 startet', 'Avvio di OpenCiv4', 'Iniciando OpenCiv4'],
		['Back to the main menu', 'Retour au menu principal', 'Zurück zum Hauptmenü', 'Ritorno al menu principale', 'De vuelta al menú principal'],
		['Turning on Blue Marble', 'Activation de Blue Marble', 'Blue Marble wird eingeschaltet', 'Attivazione di Blue Marble', 'Activando Blue Marble'],
		['Going on without a mod', 'On continue sans mod', 'Weiter ohne Mod', 'Si continua senza mod', 'Seguimos sin mod'],
		['Joining the game with %s', 'Entrée dans la partie avec %s', 'Beitritt zum Spiel mit %s', 'Ingresso nella partita con %s', 'Entrando en la partida con %s'],
		['Loading your saved game with %s', 'Chargement de ta partie avec %s', 'Dein Spielstand wird mit %s geladen', 'Caricamento della tua partita con %s', 'Cargando tu partida con %s'],
		['Starting your game with %s', 'Démarrage de ta partie avec %s', 'Dein Spiel startet mit %s', 'Avvio della tua partita con %s', 'Iniciando tu partida con %s'],
		['Joining the game', 'Entrée dans la partie', 'Beitritt zum Spiel', 'Ingresso nella partita', 'Entrando en la partida'],
		['Loading your saved game', 'Chargement de ta partie', 'Dein Spielstand wird geladen', 'Caricamento della tua partita', 'Cargando tu partida'],
		['Starting your game', 'Démarrage de ta partie', 'Dein Spiel startet', 'Avvio della tua partita', 'Iniciando tu partida'],
		['New games are played without a mod from now on. Load a Mod in the main menu changes it.', 'Les nouvelles parties se jouent désormais sans mod. « Charger un mod » dans le menu principal le change.', 'Neue Spiele laufen ab jetzt ohne Mod. „Mod laden“ im Hauptmenü ändert das.',
			'Le nuove partite si giocano d’ora in poi senza mod. "Carica un mod" nel menu principale lo cambia.', 'Las partidas nuevas se juegan desde ahora sin mod. «Cargar un mod» en el menú principal lo cambia.'],
		['New games are played with %s from now on. Load a Mod in the main menu changes it.', 'Les nouvelles parties se jouent désormais avec %s. « Charger un mod » dans le menu principal le change.', 'Neue Spiele laufen ab jetzt mit %s. „Mod laden“ im Hauptmenü ändert das.',
			'Le nuove partite si giocano d’ora in poi con %s. "Carica un mod" nel menu principale lo cambia.', 'Las partidas nuevas se juegan desde ahora con %s. «Cargar un mod» en el menú principal lo cambia.'],
		['This game is played without a mod. Your main menu stays with %s.', 'Cette partie se joue sans mod. Ton menu principal reste avec %s.', 'Dieses Spiel läuft ohne Mod. Dein Hauptmenü bleibt bei %s.', 'Questa partita si gioca senza mod. Il menu principale resta con %s.', 'Esta partida se juega sin mod. Tu menú principal sigue con %s.'],
		['This game is played with %s. Your main menu stays without a mod.', 'Cette partie se joue avec %s. Ton menu principal reste sans mod.', 'Dieses Spiel läuft mit %s. Dein Hauptmenü bleibt ohne Mod.', 'Questa partita si gioca con %s. Il menu principale resta senza mod.', 'Esta partida se juega con %s. Tu menú principal sigue sin mod.'],
		['This game is played with %s. Your main menu stays with %s.', 'Cette partie se joue avec %s. Ton menu principal reste avec %s.', 'Dieses Spiel läuft mit %s. Dein Hauptmenü bleibt bei %s.', 'Questa partita si gioca con %s. Il menu principale resta con %s.', 'Esta partida se juega con %s. Tu menú principal sigue con %s.'],
		['Closing the menu', 'Fermeture du menu', 'Das Menü wird geschlossen', 'Chiusura del menu', 'Cerrando el menú'],
		['Leaving the game before', 'Sortie de la partie précédente', 'Das vorige Spiel wird verlassen', 'Uscita dalla partita precedente', 'Saliendo de la partida anterior'],
		['Leaving the game', 'Sortie de la partie', 'Das Spiel wird verlassen', 'Uscita dalla partita', 'Saliendo de la partida'],
		["Reading the game's rules", 'Lecture des règles du jeu', 'Die Spielregeln werden gelesen', 'Lettura delle regole del gioco', 'Leyendo las reglas del juego'],
		['Meeting the other players', 'Rencontre avec les autres joueurs', 'Treffen mit den anderen Spielern', 'Incontro con gli altri giocatori', 'Encuentro con los demás jugadores'],
		['Opening the saved game', 'Ouverture de la partie sauvegardée', 'Der Spielstand wird geöffnet', 'Apertura della partita salvata', 'Abriendo la partida guardada'],
		['Making the world', 'Création du monde', 'Die Welt entsteht', 'Creazione del mondo', 'Creando el mundo'],
		['Loading %s: %s MB', 'Chargement de %s : %s Mo', '%s wird geladen: %s MB', 'Caricamento di %s: %s MB', 'Cargando %s: %s MB'],
		['Loading %s', 'Chargement de %s', '%s wird geladen', 'Caricamento di %s', 'Cargando %s'],
		['Ready', 'Prêt', 'Bereit', 'Pronto', 'Listo'],
		// what went wrong
		['This page does not have the mod “%s”.', "Cette page n'a pas le mod « %s ».", 'Diese Seite hat die Mod „%s“ nicht.', 'Questa pagina non ha il mod “%s”.', 'Esta página no tiene el mod “%s”.'],
		['Not everything could be loaded (%s). Is the connection there? Try again.', "Tout n'a pas pu être chargé (%s). La connexion est-elle là ? Réessaie.", 'Nicht alles konnte geladen werden (%s). Steht die Verbindung? Versuch es noch einmal.',
			'Non è stato possibile caricare tutto (%s). La connessione c’è? Riprova.', 'No se pudo cargar todo (%s). ¿Hay conexión? Inténtalo de nuevo.'],
		['The browser lost the graphics card. Press Play, then Load Game: the last autosave is there.', 'Le navigateur a perdu la carte graphique. Appuie sur Jouer, puis charge la partie : la dernière sauvegarde automatique est là.',
			'Der Browser hat die Grafikkarte verloren. Drücke Spielen, dann lade das Spiel: Der letzte automatische Spielstand ist da.', 'Il browser ha perso la scheda grafica. Premi Gioca, poi carica la partita: c’è l’ultimo salvataggio automatico.',
			'El navegador ha perdido la tarjeta gráfica. Pulsa Jugar y luego carga la partida: el último guardado automático está ahí.'],
		['The game cannot be shown: %s.', 'Le jeu ne peut pas être affiché : %s.', 'Das Spiel kann nicht gezeigt werden: %s.', 'Il gioco non può essere mostrato: %s.', 'No se puede mostrar el juego: %s.'],
		['The game stopped: %s', "Le jeu s'est arrêté : %s", 'Das Spiel wurde angehalten: %s', 'Il gioco si è fermato: %s', 'El juego se ha detenido: %s'],
		// the credits
		['The engine: bssth', 'Le moteur : bssth', 'Die Engine: bssth', 'Il motore: bssth', 'El motor: bssth'],
		['bssth started OpenCiv4 and gave Civilization IV a new life. They wrote a new engine for it from the ground up, without looking inside the original program: the map, the leaders, the interface and the sound of a game many of us have loved for twenty years. They also made its first browser version, and share all of it as open source. Without that work this page would not exist. Thank you, bssth!',
			"bssth a lancé OpenCiv4 et a donné une nouvelle vie à Civilization IV. C'est bssth qui a écrit un nouveau moteur à partir de zéro, sans regarder dans le programme d'origine : la carte, les dirigeants, l'interface et le son d'un jeu que beaucoup d'entre nous aiment depuis vingt ans. On doit aussi à bssth la première version pour navigateur, et tout est partagé en open source. Sans ce travail, cette page n'existerait pas. Merci, bssth !",
			'bssth hat OpenCiv4 begonnen und Civilization IV ein neues Leben geschenkt. Von bssth stammt eine ganz neue Engine, geschrieben ohne einen Blick in das Originalprogramm: die Karte, die Anführer, die Oberfläche und der Klang eines Spiels, das viele von uns seit zwanzig Jahren lieben. Auch die erste Browserversion ist von bssth, und alles ist Open Source. Ohne diese Arbeit gäbe es diese Seite nicht. Danke, bssth!',
			"bssth ha dato inizio a OpenCiv4 e una nuova vita a Civilization IV. Ha scritto da zero un nuovo motore, senza guardare dentro il programma originale: la mappa, i leader, l'interfaccia e il suono di un gioco che molti di noi amano da vent'anni. Sua è anche la prima versione per browser, e tutto è condiviso come open source. Senza questo lavoro questa pagina non esisterebbe. Grazie, bssth!",
			'bssth empezó OpenCiv4 y le dio una nueva vida a Civilization IV. Escribió un motor nuevo desde cero, sin mirar dentro del programa original: el mapa, los líderes, la interfaz y el sonido de un juego que muchos amamos desde hace veinte años. También es suya la primera versión para navegador, y lo comparte todo como código abierto. Sin ese trabajo esta página no existiría. ¡Gracias, bssth!'],
		['[OpenCiv4 on GitHub](engine) · [Its game core](core) · [The thread at CivFanatics](thread) · [Buy bssth a coffee](coffee)', '[OpenCiv4 sur GitHub](engine) · [Son cœur de jeu](core) · [Le fil sur CivFanatics](thread) · [Offrir un café à bssth](coffee)',
			'[OpenCiv4 auf GitHub](engine) · [Der Spielkern](core) · [Das Thema bei CivFanatics](thread) · [bssth einen Kaffee ausgeben](coffee)', '[OpenCiv4 su GitHub](engine) · [Il suo nucleo di gioco](core) · [La discussione su CivFanatics](thread) · [Offri un caffè a bssth](coffee)',
			'[OpenCiv4 en GitHub](engine) · [Su núcleo de juego](core) · [El hilo en CivFanatics](thread) · [Invita a bssth a un café](coffee)'],
		['Everyone who helps', 'Tous ceux qui aident', 'Alle, die mithelfen', 'Tutti quelli che aiutano', 'Todos los que ayudan'],
		['[The people who have written OpenCiv4 with bssth](people), and the players who try it and say what they find.', '[Les personnes qui ont écrit OpenCiv4 avec bssth](people), et les joueurs qui l’essaient et racontent ce qu’ils trouvent.',
			'[Die Leute, die mit bssth an OpenCiv4 geschrieben haben](people), und die Spieler, die es ausprobieren und sagen, was sie finden.', '[Le persone che hanno scritto OpenCiv4 insieme a bssth](people), e i giocatori che lo provano e raccontano cosa trovano.',
			'[Las personas que han escrito OpenCiv4 con bssth](people), y los jugadores que lo prueban y cuentan lo que encuentran.'],
		['This page', 'Cette page', 'Diese Seite', 'Questa pagina', 'Esta página'],
		['It runs [MortenLyhr’s copy of OpenCiv4](mine), where the multiplayer servers and the newest changes are; they are offered back to bssth.', 'Elle utilise [la copie d’OpenCiv4 de MortenLyhr](mine), avec les serveurs multijoueurs et les derniers changements ; ils sont proposés à bssth.',
			'Sie benutzt [MortenLyhrs Kopie von OpenCiv4](mine) mit den Mehrspieler-Servern und den neuesten Änderungen; sie werden bssth angeboten.', 'Usa [la copia di OpenCiv4 di MortenLyhr](mine), con i server multigiocatore e le ultime modifiche, che vengono proposte a bssth.',
			'Usa [la copia de OpenCiv4 de MortenLyhr](mine), con los servidores multijugador y los últimos cambios, que se ofrecen a bssth.'],
		['The mods in it', 'Les mods inclus', 'Die Mods darin', 'I mod inclusi', 'Los mods incluidos'],
		['[BUG](bug) and [BULL](bull), by EmperorFool and the BUG team. BULL runs here in [its 64-bit version](bull64).', "[BUG](bug) et [BULL](bull), par EmperorFool et l'équipe BUG. BULL tourne ici dans [sa version 64 bits](bull64).", '[BUG](bug) und [BULL](bull) von EmperorFool und dem BUG-Team. BULL läuft hier in [seiner 64-Bit-Version](bull64).',
			'[BUG](bug) e [BULL](bull), di EmperorFool e del team BUG. BULL gira qui nella [sua versione a 64 bit](bull64).', '[BUG](bug) y [BULL](bull), de EmperorFool y el equipo de BUG. BULL funciona aquí en [su versión de 64 bits](bull64).'],
		['[Blue Marble](marble), by Kai Fiebach (ColdFever), after NASA’s pictures of the Earth.', '[Blue Marble](marble), par Kai Fiebach (ColdFever), d’après les images de la Terre de la NASA.', '[Blue Marble](marble) von Kai Fiebach (ColdFever), nach den Bildern der Erde von der NASA.',
			'[Blue Marble](marble), di Kai Fiebach (ColdFever), dalle immagini della Terra della NASA.', '[Blue Marble](marble), de Kai Fiebach (ColdFever), a partir de las imágenes de la Tierra de la NASA.'],
		['Also inside', 'Également à l’intérieur', 'Außerdem darin', 'Contiene anche', 'También dentro'],
		['The game', 'Le jeu', 'Das Spiel', 'Il gioco', 'El juego'],
		['Sid Meier’s Civilization IV is by Firaxis Games. OpenCiv4 has nothing to do with Firaxis or Take-Two. None of the game’s files are on this page: the picture, the letters and everything you play come from your own copy.',
			"Sid Meier's Civilization IV est de Firaxis Games. OpenCiv4 n'a aucun lien avec Firaxis ou Take-Two. Aucun fichier du jeu n'est sur cette page : l'image, les lettres et tout ce que tu joues viennent de ton propre exemplaire.",
			'Sid Meier’s Civilization IV ist von Firaxis Games. OpenCiv4 hat nichts mit Firaxis oder Take-Two zu tun. Keine Dateien des Spiels liegen auf dieser Seite: Das Bild, die Schrift und alles, was du spielst, kommen aus deinem eigenen Exemplar.',
			"Sid Meier's Civilization IV è di Firaxis Games. OpenCiv4 non ha nulla a che fare con Firaxis o Take-Two. Nessun file del gioco è su questa pagina: l'immagine, i caratteri e tutto ciò che giochi vengono dalla tua copia.",
			"Sid Meier's Civilization IV es de Firaxis Games. OpenCiv4 no tiene nada que ver con Firaxis ni Take-Two. Ningún archivo del juego está en esta página: la imagen, las letras y todo lo que juegas vienen de tu propia copia."],
	],
};
