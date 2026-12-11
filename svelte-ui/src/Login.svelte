<!-- Anmeldung im Heimnetz: erscheint nur, wenn die Lampe mit 401 antwortet (Zugriff über die Heimnetz-Adresse,
     Hotspot mit Passwort). Einmal das Hotspot-Passwort eingeben → Token im Browser (lib/api.js), danach nie wieder
     auf diesem Gerät — bis das Hotspot-Passwort geändert wird. Über den Hotspot erscheint sie nie. -->
<script>
  import { login } from "./lib/api.js";
  import { t } from "./lib/i18n.js";

  let password = "";
  let showPw = false; // Augen-Knopf: Passwort im Klartext zeigen
  let busy = false;
  let error = "";

  // Passwort senden; bei Erfolg neu laden, damit Daten und Push-Verbindung (mit Token) frisch starten
  async function submit() {
    if (!password || busy) return;
    busy = true;
    error = "";
    try {
      await login(password);
      location.reload();
    } catch (e) {
      error = e.status === 401 ? $t("login.wrong") : e.message;
      busy = false;
    }
  }
</script>

<main class="container login">
  <img src="/meerkat.avif" alt={$t("main.meerkatAlt")} class="login-img" />
  <h1>{$t("login.title")}</h1>
  <p class="muted">{$t("login.text")}</p>
  <form on:submit|preventDefault={submit}>
    <label for="loginPw">{$t("login.pw")}</label>
    <div class="pw-wrap">
      <input id="loginPw" type={showPw ? "text" : "password"} autocomplete="current-password" value={password}
        on:input={(e) => (password = e.target.value)} disabled={busy} />
      <button type="button" class="pw-toggle" aria-pressed={showPw}
        aria-label={$t(showPw ? "login.hidePw" : "login.showPw")} title={$t(showPw ? "login.hidePw" : "login.showPw")}
        on:click={() => (showPw = !showPw)}>{showPw ? "🙈" : "👁"}</button>
    </div>
    {#if error}<small class="login-error">{error}</small>{/if}
    <button class="btn-blue" type="submit" disabled={busy || !password} aria-busy={busy}>{$t("login.btn")}</button>
  </form>
</main>

<style>
  .login {
    max-width: 26rem;
    padding-top: 2rem;
    text-align: center;
  }

  .login form {
    text-align: left;
  }

  .login-img {
    width: 6rem;
    height: auto;
  }

  .login-error {
    display: block;
    margin: -0.5rem 0 0.75rem;
    color: var(--pico-del-color, #c62828);
  }

  .login button[type="submit"] {
    width: 100%;
  }

  /* Augen-Knopf rechts im Passwortfeld */
  .pw-wrap {
    position: relative;
  }
  .pw-wrap input {
    padding-right: 3rem;
  }
  .pw-toggle {
    position: absolute;
    top: 0;
    right: 0;
    height: var(--pico-form-element-height, 2.75rem);
    width: 2.75rem;
    margin: 0;
    padding: 0;
    border: none;
    background: transparent;
    color: inherit;
    font-size: 1.1rem;
    line-height: 1;
  }
</style>
