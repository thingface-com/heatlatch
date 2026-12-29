// The look of the pages the board serves (main.cpp): the style sheet and the icons, all in flash.
//
// The colors and the tf-* pieces are ThingFace's (thingface-ui 1: thingface-tokens.css and
// thingface-ui.css, Copyright 2026 START BIT SISTEMAS LTDA, Apache License 2.0), so these pages match
// the cloud one. Only what the pages use was copied, shortened: the board has to work with no
// internet, so nothing here points outside it. The theme is the system's and so is the font.
// The hl-* pieces are HeatLatch's own.
//
// Everything here is PROGMEM: read it only through the _P functions (Page::add_P). On the ESP8266 a
// plain byte read from flash is an exception.
#pragma once

#include <Arduino.h>

static const char CSS[] PROGMEM = R"CSS(
:root{color-scheme:light;--tf-bg:#f5f6f8;--tf-surface:#ffffff;--tf-surface-2:#eef1f4;--tf-field:#ffffff;--tf-hover:#f0f2f5;--tf-border:#e4e7ec;--tf-border-strong:#d5dae1;--tf-border-control:#808a99;--tf-text:#0b1220;--tf-text-muted:#4d5766;--tf-link:#1d4fd0;--tf-accent:#f2a93b;--tf-accent-hover:#e69a26;--tf-on-accent:#0e1a2b;--tf-accent-border:#c27a0e;--tf-control:#0e1a2b;--tf-on-control:#ffffff;--tf-ok:#0f766e;--tf-ok-bg:#e3f5f1;--tf-ok-border:#a5dcd3;--tf-danger:#b42318;--tf-danger-bg:#fdecea;--tf-danger-border:#f2b8b2;--tf-data-1:#c27a0e;--tf-data-2:#0e9384;--tf-data-3:#2563eb;--tf-shadow-1:0 1px 2px #1018280d;--tf-focus-ring:0 0 0 2px #ffffff,0 0 0 4px #2563eb}
@media(prefers-color-scheme:dark){:root{color-scheme:dark;--tf-bg:#0a101a;--tf-surface:#131c2b;--tf-surface-2:#1a2537;--tf-field:#0d1522;--tf-hover:#1b273a;--tf-border:#263247;--tf-border-strong:#34435c;--tf-border-control:#6a7a93;--tf-text:#e8ecf3;--tf-text-muted:#a3aec0;--tf-link:#93c5fd;--tf-accent-hover:#f7c46f;--tf-accent-border:#f2a93b;--tf-control:#d9dee5;--tf-on-control:#0e1a2b;--tf-ok:#1fb6a6;--tf-ok-bg:rgba(31,182,166,.12);--tf-ok-border:#1c5a55;--tf-danger:#f87171;--tf-danger-bg:#3a1714;--tf-danger-border:#7c2b26;--tf-data-1:#f2a93b;--tf-data-2:#1fb6a6;--tf-data-3:#93c5fd;--tf-shadow-1:none;--tf-focus-ring:0 0 0 2px #131c2b,0 0 0 4px #93c5fd}}
html{background:var(--tf-bg);-webkit-text-size-adjust:100%;text-size-adjust:100%}
body{margin:0;color:var(--tf-text);font:400 15px/22px system-ui,-apple-system,"Segoe UI",Roboto,sans-serif;-webkit-tap-highlight-color:transparent}
*,::before,::after{box-sizing:border-box}
a{color:var(--tf-link);text-underline-offset:3px}
p,dl,dd{margin:0}
svg{flex:none;fill:none;stroke:currentColor;stroke-width:2;stroke-linecap:round;stroke-linejoin:round}
.tf-page,.hl-form{display:grid;grid-template-columns:minmax(0,1fr);gap:16px}
.tf-page{max-width:720px;margin:0 auto;padding:16px}
.tf-title{margin:0;font-size:22px;line-height:28px;font-weight:600;letter-spacing:-.01em}
.tf-heading{margin:0;font-size:15px;line-height:22px;font-weight:600}
.tf-heading span{font-weight:400;color:var(--tf-text-muted)}
.tf-muted{margin:0;font-size:13px;line-height:20px;font-weight:400;color:var(--tf-text-muted);overflow-wrap:anywhere}
.tf-card{display:grid;grid-template-columns:minmax(0,1fr);align-content:start;gap:16px;padding:16px;border:1px solid var(--tf-border);border-radius:12px;background:var(--tf-surface);box-shadow:var(--tf-shadow-1)}
.tf-button{display:flex;align-items:center;justify-content:center;width:100%;min-height:44px;padding:0 16px;border:1px solid var(--tf-border-strong);border-radius:8px;background:var(--tf-surface);color:var(--tf-text);font:600 15px/20px system-ui,-apple-system,"Segoe UI",Roboto,sans-serif;text-decoration:none;cursor:pointer}
.tf-button:hover{background:var(--tf-hover);border-color:var(--tf-border-control)}
.tf-button-primary{background:var(--tf-accent);border-color:var(--tf-accent-border);color:var(--tf-on-accent)}
.tf-button-primary:hover{background:var(--tf-accent-hover);border-color:var(--tf-accent-border)}
.tf-field{display:grid;gap:6px;position:relative}
.tf-label{font-size:13px;line-height:20px;font-weight:600}
.tf-input{width:100%;min-height:44px;padding:0 52px 0 12px;border:1px solid var(--tf-border-control);border-radius:8px;background:var(--tf-field);color:var(--tf-text);font:inherit;font-size:16px;font-variant-numeric:tabular-nums;-moz-appearance:textfield;appearance:textfield}
.tf-input::-webkit-inner-spin-button{-webkit-appearance:none;margin:0}
.tf-field span{position:absolute;right:12px;bottom:11px;color:var(--tf-text-muted);pointer-events:none}
.tf-switch{-webkit-appearance:none;appearance:none;flex:none;position:relative;width:52px;height:32px;margin:0;border-radius:99px;background:var(--tf-border-control);cursor:pointer}
.tf-switch::before{content:"";position:absolute;inset:-6px 0}
.tf-switch::after{content:"";position:absolute;top:4px;left:4px;width:24px;height:24px;border-radius:50%;background:var(--tf-on-control)}
.tf-switch:checked{background:var(--tf-control)}
.tf-switch:checked::after{left:24px}
.tf-badge{display:inline-flex;flex:none;align-items:center;gap:6px;min-height:24px;padding:0 10px;border-radius:99px;background:var(--tf-surface-2);color:var(--tf-text-muted);font-size:13px;line-height:18px;font-weight:500;white-space:nowrap}
.tf-badge::before{content:"";width:8px;height:8px;border-radius:50%;box-shadow:inset 0 0 0 1.5px currentColor}
.hl-on{background:var(--tf-control);color:var(--tf-on-control)}
.hl-on::before{background:currentColor}
.hl-wait{color:var(--tf-text)}
.hl-wait::before{display:none}
.tf-note{display:flex;gap:10px;padding:12px 14px;border:1px solid var(--tf-ok-border);border-radius:8px;background:var(--tf-ok-bg);font-size:14px;line-height:20px}
.tf-note svg{color:var(--tf-ok)}
.tf-note b{font-weight:600}
.tf-note-danger{border-color:var(--tf-danger-border);background:var(--tf-danger-bg)}
.tf-note-danger svg{color:var(--tf-danger)}
.c{color:var(--tf-data-3)}.h{color:var(--tf-data-1)}
.hl-close{gap:12px}
.hl-hero{position:relative}
.hl-num{display:flex;align-items:baseline;gap:6px;font-size:64px;line-height:72px;font-weight:600;letter-spacing:-.03em;font-variant-numeric:tabular-nums}
.hl-num small{font-size:22px;font-weight:500;letter-spacing:0;color:var(--tf-text-muted)}
.hl-say{display:flex;align-items:center;gap:8px;margin-top:4px;font-weight:500}
.hl-off{color:var(--tf-text-muted)}
.hl-gear{position:absolute;top:0;right:0;width:44px;padding:0}
.hl-ruler{position:relative;display:grid;gap:8px;font-size:13px;line-height:20px;font-variant-numeric:tabular-nums;white-space:nowrap}
.hl-read{padding-top:24px}
.hl-lane{display:grid;grid-template-columns:56px minmax(0,1fr);gap:8px;color:var(--tf-text-muted)}
.hl-lane div{position:relative;height:20px;border-radius:4px;background:var(--tf-surface-2)}
.hl-lane i{position:absolute;top:0;bottom:0;min-width:2px;border-radius:4px;background:currentColor}
.hl-lane div span{position:absolute;color:var(--tf-text)}
.hl-mark,.hl-now{position:absolute;left:calc(64px + (100% - 64px)*var(--t))}
.hl-mark{top:20px;bottom:-4px;width:4px;margin-left:-2px;border-radius:2px;background:var(--tf-data-2);box-shadow:0 0 0 2px var(--tf-surface)}
.hl-now{top:0;transform:translateX(-50%);line-height:18px;font-weight:500}
.hl-relay{display:flex;gap:12px}
.hl-relay+.hl-relay{padding-top:16px;border-top:1px solid var(--tf-border)}
.hl-relay>div,.hl-top>div{flex:1 1 0;min-width:0}
.hl-ico{flex:none;display:flex;align-items:center;justify-content:center;width:36px;height:36px;border-radius:8px;background:var(--tf-surface-2)}
.hl-row{display:flex;align-items:center;justify-content:space-between;gap:8px}
.hl-note{margin-top:2px;font-size:14px;line-height:20px}
.hl-lims{display:flex;flex-wrap:wrap;gap:0 12px;margin-top:2px;font-variant-numeric:tabular-nums}
dl{display:grid;gap:8px;font-size:14px;line-height:20px}
dl div{display:flex;justify-content:space-between;gap:16px}
dt{flex:none;color:var(--tf-text-muted)}
dd{min-width:0;text-align:right;font-variant-numeric:tabular-nums;overflow-wrap:anywhere}
dd a{display:inline-flex;align-items:center;min-height:44px;margin:-12px 0}
.hl-back{display:inline-flex;align-items:center;gap:4px;min-height:44px;margin:0 0 4px -4px;padding-right:8px;text-decoration:none}
.hl-top{display:flex;align-items:center;gap:12px}
.hl-top label{cursor:pointer}
.hl-top .tf-switch{order:1}
.hl-top .tf-switch:checked~label span+span,.hl-top .tf-switch:not(:checked)~label span:first-child{display:none}
.hl-two{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:12px}
.hl-set{display:grid;gap:8px}
.tf-card:has(>.hl-top .tf-switch:not(:checked)):not(:has(:invalid))>:not(.hl-top){display:none}
.hl-wide{padding-right:84px}
.hl-fail{min-height:57px;padding-top:12px;border-top:1px solid var(--tf-border);cursor:pointer}
.hl-code{padding:8px 12px;border-radius:8px;background:var(--tf-surface-2)}
.hl-code code{font:400 15px/22px ui-monospace,"Cascadia Mono",Consolas,monospace}
:focus-visible{outline:2px solid transparent;box-shadow:var(--tf-focus-ring)}
@media(forced-colors:active){.tf-switch{border:1px solid ButtonText}.tf-switch,.tf-switch::after,.hl-lane i,.hl-mark{forced-color-adjust:none}.tf-switch{background:Canvas}.tf-switch::after{top:3px;left:3px;background:ButtonText}.tf-switch:checked,.hl-lane i{background:Highlight}.tf-switch:checked::after{background:HighlightText}.hl-mark{background:CanvasText;box-shadow:none}.hl-num,.hl-num small{forced-color-adjust:none;color:CanvasText}:focus-visible{outline-color:Highlight}}
)CSS";

// Line icons on a 24 x 24 grid: only what goes inside the <svg> (icon() in main.cpp writes the tag,
// the CSS gives the stroke, in the color of the text around it).
static const char ICON_COOL[] PROGMEM =
    "<path d=\"M12 2v20M4.5 6.5l15 11M19.5 6.5l-15 11M9.5 3.5 12 6l2.5-2.5M9.5 20.5 12 18l2.5 2.5\"/>";
static const char ICON_HEAT[] PROGMEM =
    "<path d=\"M12 22c4 0 7-2.7 7-6.6 0-3.2-2-5.4-3.6-7.4-.6 1.6-1.6 2.6-2.9 3C13 7.5 11.4 4.4 9 2c.2 3.2-1.3 5.3-2.8 "
    "7.2C5 10.8 5 12.6 5 15.4 5 19.3 8 22 12 22Z\"/>";
static const char ICON_CLOCK[] PROGMEM = "<circle cx=\"12\" cy=\"12\" r=\"9\"/><path d=\"M12 7v5l3 2\"/>";
static const char ICON_SETTINGS[] PROGMEM =
    "<path d=\"M4 7h10M18 7h2M4 17h4M12 17h8\"/><circle cx=\"16\" cy=\"7\" r=\"2\"/><circle cx=\"10\" cy=\"17\" r=\"2\"/>";
static const char ICON_BACK[] PROGMEM = "<path d=\"M15 6l-6 6 6 6\"/>";
static const char ICON_OK[] PROGMEM = "<path d=\"M5 12.5l4.5 4.5L19 7.5\"/>";
static const char ICON_ERROR[] PROGMEM = "<circle cx=\"12\" cy=\"12\" r=\"9\"/><path d=\"M12 7.5v5.5M12 16.5v.1\"/>";
