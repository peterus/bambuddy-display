#pragma once
// The one page the phone setup server (app/phone_setup.h) serves: static,
// German, no external resources, nothing stored on the device ever filled
// in. Its script posts the form to /setup (x-www-form-urlencoded plus the
// X-Pocket-Setup header, which keeps other origins out: their request would
// need a CORS preflight the device never answers) and shows the answer.

namespace pocket {

/// The page's policy: only its own script (by hash: update it with the
/// script, test_phone_setup checks it), its own styles and requests to the
/// device itself.
constexpr const char* kPhoneSetupCsp =
    "default-src 'none'; script-src 'sha256-+0BNvdN1sDGxpDJfVEj18bcyf0VwV3LbAT8claUuCTU='; "
    "style-src 'unsafe-inline'; connect-src 'self'; form-action 'none'; "
    "frame-ancestors 'none'; base-uri 'none'";

constexpr char kPhoneSetupPage[] = R"HTML(<!DOCTYPE html>
<html lang="de"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Bambuddy Display einrichten</title>
<style>
body{font-family:system-ui,sans-serif;background:#16181d;color:#e8eaed;margin:0;padding:16px}
main{max-width:480px;margin:auto}
h1{font-size:1.3em}
label{display:block;margin:14px 0 4px;color:#aab}
input{box-sizing:border-box;width:100%;padding:12px;font-size:1.05em;border-radius:8px;border:1px solid #445;background:#22252c;color:#fff}
details{margin-top:18px}
summary{color:#aab}
small{color:#889}
button{margin-top:20px;width:100%;padding:14px;font-size:1.1em;border:0;border-radius:8px;background:#2f7de1;color:#fff}
button:disabled{opacity:.5}
#m{margin-top:16px;padding:12px;border-radius:8px;display:none}
.ok{background:#1d4d2b}.err{background:#5a1f1f}.wait{background:#2a2d35}
</style></head><body><main>
<h1>Bambuddy Display einrichten</h1>
<p><small>Leere Felder bleiben unverändert. Gespeicherte Werte werden hier nie angezeigt.</small></p>
<form id="f" autocomplete="off">
<label for="pin">PIN (steht auf dem Display)</label>
<input id="pin" name="pin" inputmode="numeric" pattern="[0-9]{6}" maxlength="6" required autocomplete="one-time-code">
<label for="url">Bambuddy-Adresse</label>
<input id="url" name="url" type="url" placeholder="http://192.168.1.10:8000" maxlength="127" autocapitalize="off">
<label for="key">API-Schlüssel</label>
<input id="key" name="key" type="password" placeholder="bb_..." maxlength="128" autocapitalize="off" spellcheck="false">
<small>In Bambuddy: Einstellungen &rarr; API-Schlüssel (Lesen genügt)</small>
<details><summary>WLAN ändern</summary>
<small>Das Gerät verlässt danach dieses WLAN; das Ergebnis zeigt das Display.</small>
<label for="ssid">WLAN-Name (2,4 GHz)</label>
<input id="ssid" name="ssid" maxlength="32" autocapitalize="off">
<label for="pass">WLAN-Passwort</label>
<input id="pass" name="pass" type="password" maxlength="64">
</details>
<label><input type="checkbox" id="show" style="width:auto"> Eingaben anzeigen</label>
<button id="b">Speichern und testen</button>
</form>
<div id="m"></div>
</main><script>
var f=document.getElementById('f'),m=document.getElementById('m'),b=document.getElementById('b');
document.getElementById('show').onchange=function(){
['key','pass'].forEach(function(i){document.getElementById(i).type=this.checked?'text':'password'},this)};
function say(c,t){m.className=c;m.textContent=t;m.style.display='block'}
f.onsubmit=function(e){e.preventDefault();
var d=new URLSearchParams(),v=function(i){return document.getElementById(i).value};
var u=v('url').trim();if(u&&u.indexOf('://')<0)u='http://'+u;
d.append('pin',v('pin').trim());d.append('url',u);d.append('key',v('key').trim());
d.append('ssid',v('ssid'));d.append('pass',v('pass'));
b.disabled=true;say('wait','Gesendet – das Gerät speichert und testet die Verbindung …');
fetch('/setup',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded','X-Pocket-Setup':'1'},body:d.toString()})
.then(function(r){return r.json()}).then(function(j){
say(j.ok?'ok':'err',j.msg);if(j.retry)b.disabled=false;else f.reset()})
.catch(function(){say('err','Keine Antwort vom Gerät – siehe Display.');b.disabled=false})};
</script></body></html>
)HTML";

}  // namespace pocket
