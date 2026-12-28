"""The cloud page in a real browser against a simulated board, by the JSON of the old firmware and by the contract:
    python page_contract.py <thingface-js checkout> <json|contract>
Needs Node.js, Chrome and playwright. The two formats can run at the same time."""
import os, re, socket, subprocess, sys, time
from pathlib import Path
from playwright.sync_api import sync_playwright

HERE = Path(__file__).resolve().parent
WEB = HERE.parent / "web"
failures = 0


def check(what, ok, got=""):
    global failures
    failures += not ok
    print("ok  " if ok else "FAIL", what, "" if ok else f"(got: {got!r})", flush=True)


def until(what, read, want, limit=8.0):
    end = time.time() + limit
    while True:
        v = read()
        if want(v) or time.time() > end:
            return check(what, want(v), v)
        time.sleep(0.1)


def free_port():
    while True:
        with socket.socket() as a, socket.socket(socket.AF_INET6) as b:
            a.bind(("127.0.0.1", 0))
            try:
                b.bind(("::1", a.getsockname()[1]))
                return a.getsockname()[1]
            except OSError:
                continue


fmt, port = sys.argv[2], free_port()
sim = subprocess.Popen(["node", str(Path(sys.argv[1]) / "sim" / "cli.ts"), str(WEB), "--device", str(HERE / "page_device.mjs"),
                        "--port", str(port), "--no-reload"],
                       env={**os.environ, "FORMAT": fmt}, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
try:
    with sync_playwright() as pw:
        browser = pw.chromium.launch(channel="chrome")
        time.sleep(1.5)
        portal = browser.new_page(viewport={"width": 1500, "height": 1000})
        portal.on("pageerror", lambda x: check("no script error", False, str(x)))
        portal.goto(f"http://127.0.0.1:{port}/")
        p = portal.frame_locator("#moldura")
        text = lambda s: p.locator(s).inner_text()
        until("the temperature", lambda: text("#t"), lambda v: v == "26,4", 12)
        until("the Wi-Fi signal and the uptime", lambda: p.locator("#brief").text_content(), lambda v: "61 dBm" in v and "1 h 2 min" in v.replace("\u00a0", " "))
        until("the IP", lambda: text("#ip"), lambda v: v == "192.0.2.7")
        until("both relays off", lambda: text("#cool-state") + text("#heat-state"), lambda v: v == "DesligadoDesligado")
        check("the limits", text("#cool-on") == "27,0 °C" and text("#heat-off") == "24,0 °C", text("#cool-on") + text("#heat-off"))

        def save(**fields):
            p.locator("#go-config").click()
            for k, v in fields.items():
                p.locator(f"[name={k}]").fill(v)
            p.locator("#save").click()

        time.sleep(17)  # nothing changes on the board: the signs of life keep the reading live (15 s)
        check("17 s with nothing changing: still live", "dBm" in p.locator("#brief").text_content(), p.locator("#brief").text_content())
        save(c_on="26", c_off="25")
        until("saved: the board waits to cool", lambda: text("#cool-state"), lambda v: v == "Aguardando")
        read = lambda: int((re.findall(r"\d+", text("#cool-note")) or ["0"])[0])
        until("the wait, counted down", read, lambda v: 30 <= v <= 40)
        a, t0 = read(), time.time()
        time.sleep(6)
        d = a - read() - (time.time() - t0)
        check("the count goes at the pace of the clock", abs(d) <= 1.6, d)
        save(h_off="25.5")
        until("a rejection marks its field", lambda: p.locator("[name=h_off]").get_attribute("aria-invalid"), lambda v: v == "true")
        p.locator("[name=h_on]").fill("10")
        p.locator("[name=h_off]").fill("20")
        p.locator("#save").click()
        until("the sensor fault", lambda: p.locator("#fault").is_visible(), bool)
        save(h_on="22", h_off="24", c_on="27")
        until("the sensor back", lambda: text("#t"), lambda v: v == "26,4")
        portal.locator("#alternar").click()
        until("the board offline: the last known state", lambda: "dBm" in p.locator("#brief").text_content(), lambda v: not v)
        check("with the temperature still there", text("#t") == "26,4", text("#t"))
        portal.reload()
        until("reloaded with the board offline: the state the cloud kept", lambda: text("#t"), lambda v: v == "26,4", 12)
        check("and not as a reading of now", "dBm" not in p.locator("#brief").text_content(), p.locator("#brief").text_content())
        p.locator("#go-config").click()
        check("Save is off", p.locator("#save").is_disabled())
        p.locator("#go-dashboard").click()
        portal.locator("#alternar").click()
        until("back online: live again", lambda: p.locator("#brief").text_content(), lambda v: "dBm" in v, 15)
        browser.close()
finally:
    sim.kill()
    sim.wait()
print(f"{fmt}: {failures} failure(s)")
sys.exit(1 if failures else 0)
