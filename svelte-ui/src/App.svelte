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
  import { connectEvents, disconnectEvents, sseConnected } from "./lib/events.js";
  import { t } from "./lib/i18n.js";

  let page = "main"; // 'main' | 'settings'
  // true = Zugang bestätigt (/ping mit 200 beantwortet): erst dann Portal zeigen, Daten laden, Push verbinden
  let authorized = false;
  let pingInterval;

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
  async function checkConnectivity() {
    const ok = await ping();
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

  // Seitentitel folgt der gewählten Sprache und dem Namen der Lampe
  $: document.title = $t("main.title", { name: $lampName });

  onMount(() => {
    // Sofort prüfen (bestätigt auch das Token); Portal, Daten und Push-Verbindung startet erst startPortal()
    // nach bestätigtem Zugang
    checkConnectivity();
    pingInterval = setInterval(checkConnectivity, 10000);
  });

  onDestroy(() => {
    clearInterval(pingInterval);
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
