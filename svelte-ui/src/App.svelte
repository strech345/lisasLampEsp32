<!-- App-Rahmen: Seitenwechsel Hauptseite ↔ Einstellungen, Verbindungsprüfung zur Lampe und Anmeldung im
     Heimnetz (Login.svelte, sobald die Lampe mit 401 antwortet). -->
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
      configStore.load();
      loadLampName();
    } else if (ok && page === "main" && !$sseConnected) {
      // Set-Wechsel am Drehknopf sichtbar machen — nur ohne Push-Verbindung (sonst meldet die Lampe ihn selbst)
      configStore.syncActiveSet();
    } else if (!ok && wasOnline && !$expectedOffline) {
      messageStore.showPersistent("error", $t("app.connLost"));
    }
  }

  // Seitentitel folgt der gewählten Sprache und dem Namen der Lampe
  $: document.title = $t("main.title", { name: $lampName });

  onMount(() => {
    loadLampName(); // Name, Party-Tage, Lautsprecher (sonst erst nach einem Verbindungsabbruch: online startet true)
    checkConnectivity(); // sofort beim Start
    pingInterval = setInterval(checkConnectivity, 10000);
    connectEvents(); // Push-Nachrichten der Lampe (Szene, Konfiguration, Protokoll)
  });

  onDestroy(() => {
    clearInterval(pingInterval);
    disconnectEvents();
  });
</script>

{#if $needsLogin}
  <Login />
{:else if page === "main"}
  <Main onNavigateToSettings={navigateToSettings} />
{:else if page === "settings"}
  <Settings onNavigateBack={navigateToMain} />
{/if}
