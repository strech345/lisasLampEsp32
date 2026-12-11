<!-- App-Rahmen: Seitenwechsel Hauptseite ↔ Einstellungen, Verbindungsprüfung zur Lampe und Anmeldung im
     Heimnetz (Login.svelte, sobald die Lampe mit 401 antwortet). Das Portal (Main/Settings) erscheint erst, wenn
     der erste /ping den Zugang bestätigt hat (gültiges Token oder Hotspot) — vorher fragt die Seite keine Daten ab,
     sonst blitzte es beim Neuladen ohne gültiges Token kurz vor der Anmeldung auf. -->
<script>
  import { onMount, onDestroy } from "svelte";
  import Main from "./Main.svelte";
  import Settings from "./Settings.svelte";
  import Login from "./Login.svelte";
  import { ping, needsLogin } from "./lib/api.js";
  import { online, expectedOffline } from "./stores/connectionStore.js";
  import { configStore } from "./stores/configStore.js";
  import { lampName, loadLampName } from "./stores/systemStore.js";
  import { messageStore } from "./stores/messageStore.js";
  import { connectEvents, disconnectEvents, reconnectEvents, sseConnected } from "./lib/events.js";
  import { t } from "./lib/i18n.js";

  let page = "main"; // 'main' | 'settings'
  // true = Zugang bestätigt (/ping mit 200 beantwortet): erst dann Portal zeigen, Daten laden, Push verbinden
  let authorized = false;
  let pingInterval;

  // Schnell nachfassen: Kommt man zur Seite zurück (Handy war aus, Tab im Hintergrund, WLAN wieder da) oder bricht
  // die Verbindung ab, prüft die Seite sofort und — solange die Lampe nicht antwortet — noch nach 1, 2 und 4 s
  // (kurzes Zeitlimit: die Lampe antwortet in < 0,5 s). Danach gilt wieder nur der 10-s-Takt: keine Dauerabfragen.
  const BURST_DELAYS_MS = [0, 1000, 2000, 4000];
  const BURST_TIMEOUT_MS = 2000;
  let burstTimer = null;
  let checking = false; // eine Prüfung läuft: keine zweite gleichzeitig

  function quickReconnect() {
    clearTimeout(burstTimer);
    let step = 0;
    const next = async () => {
      await checkConnectivity(BURST_TIMEOUT_MS);
      if ($online) {
        reconnectEvents(); // Push-Verbindung gleich mit, ohne auf den Browser zu warten
        return;
      }
      step++;
      if (step < BURST_DELAYS_MS.length) burstTimer = setTimeout(next, BURST_DELAYS_MS[step]);
    };
    next();
  }

  // Seite wieder sichtbar bzw. Netz wieder da → schnell nachfassen
  function onVisible() {
    if (!document.hidden) quickReconnect();
  }

  // Zur Einstellungsseite wechseln
  function navigateToSettings() {
    page = "settings";
  }

  // Zur Hauptseite zurück
  function navigateToMain() {
    page = "main";
  }

  // Prüft die Verbindung; bei Verlust alle Eingaben sperren (online=false) und Hinweis zeigen,
  // bei Rückkehr Hinweis ausblenden und die Konfiguration neu laden
  async function checkConnectivity(timeoutMs = 5000) {
    if (checking) return;
    checking = true;
    const ok = await ping(timeoutMs);
    checking = false;
    let wasOnline;
    online.update((v) => ((wasOnline = v), ok));
    if (ok && !wasOnline) {
      messageStore.hide();
      if (authorized) {
        configStore.load();
        loadLampName();
      }
    } else if (ok && authorized && !$needsLogin && page === "main" && !$sseConnected) {
      // Set-Wechsel am Drehknopf sichtbar machen — nur ohne Push-Verbindung (sonst meldet die Lampe ihn selbst)
      configStore.syncActiveSet();
    } else if (!ok && wasOnline && !$expectedOffline) {
      messageStore.showPersistent("error", $t("app.connLost"));
    }
    if (!ok && wasOnline) quickReconnect(); // gerade abgebrochen: kurz nachfassen
    if (ok && !$needsLogin && !authorized) startPortal(); // erster bestätigter Zugang (ping: 401 setzt needsLogin)
  }

  // Zugang bestätigt: Portal anzeigen (Main lädt beim Einhängen die Konfiguration), Name und Push-Verbindung holen
  function startPortal() {
    authorized = true;
    loadLampName(); // Name, Party-Tage, Lautsprecher
    connectEvents(); // Push-Nachrichten der Lampe (Szene, Konfiguration, Protokoll)
  }

  // Anmeldung nötig (Token abgelaufen, abgemeldet): keine Push-Verbindung mit ungültigem Token offen lassen
  $: if ($needsLogin) disconnectEvents();

  // 10-s-Takt; im Hintergrund (Handy aus, anderer Tab) keine Abfragen — beim Zurückkommen prüft onVisible sofort
  function tick() {
    if (!document.hidden) checkConnectivity();
  }

  // Seitentitel folgt der gewählten Sprache und dem Namen der Lampe
  $: document.title = $t("main.title", { name: $lampName });

  onMount(() => {
    // Sofort prüfen (bestätigt auch das Token) und bei Fehlschlag kurz nachfassen; Portal, Daten und Push-Verbindung
    // startet erst startPortal() nach bestätigtem Zugang
    quickReconnect();
    pingInterval = setInterval(tick, 10000);
    document.addEventListener("visibilitychange", onVisible);
    window.addEventListener("pageshow", onVisible); // aus dem Verlauf zurück (Seite lag eingefroren im Speicher)
    window.addEventListener("online", onVisible); // Gerät meldet: Netz wieder da
  });

  onDestroy(() => {
    clearInterval(pingInterval);
    clearTimeout(burstTimer);
    document.removeEventListener("visibilitychange", onVisible);
    window.removeEventListener("pageshow", onVisible);
    window.removeEventListener("online", onVisible);
    disconnectEvents();
  });
</script>

{#if $needsLogin}
  <Login />
{:else if !authorized}
  <!-- Zugang wird geprüft (meist < 0,5 s): leer lassen; erst nach 1 s ein Ladehinweis, damit nichts aufblitzt -->
  <main class="container auth-wait" aria-busy="true"></main>
{:else if page === "main"}
  <Main onNavigateToSettings={navigateToSettings} />
{:else if page === "settings"}
  <Settings onNavigateBack={navigateToMain} />
{/if}

<style>
  /* Ladehinweis erst nach 1 s einblenden (schnelle Prüfung bleibt unsichtbar) */
  .auth-wait {
    padding-top: 4rem;
    text-align: center;
    opacity: 0;
    animation: auth-wait-show 0s 1s forwards;
  }
  @keyframes auth-wait-show {
    to {
      opacity: 1;
    }
  }
</style>
