#pragma once
// =============================================================================
//  page_head.h: the fixed part of the dashboard page (head, refresh, CSS).
//  Only data, no code. Edit the look here; main.cpp's page() adds the live values.
//  Put this file in the PlatformIO include/ folder next to secret.h.
// =============================================================================

// Fixed part of the page: head, auto-refresh and all the CSS
const char PAGE_HEAD[] = R"rawliteral(<!DOCTYPE html>
<html>
<head>
  <meta http-equiv="refresh" content="2">
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <style>
    /* Whole page: deep navy background, light text (goes with the blue buttons) */
    body {
      background: #0f172a;
      color: #f1f5f9;
      /* Each device uses the first font in this list that it has */
      font-family: system-ui, -apple-system, "Segoe UI", Roboto, Helvetica, Arial, sans-serif;
      -webkit-font-smoothing: antialiased;
      text-align: center;
      margin: 0;
      padding: 16px;
    }

    /* Two cards per row */
    .grid {
      display: grid;
      grid-template-columns: 1fr 1fr;
      gap: 12px;
    }

    /* One box per reading */
    .card {
      background: #1e293b;
      border-radius: 12px;
      padding: 16px;
      color: white;
    }

    /* A card on its own row, centred, same width as the others */
    .center {
      grid-column: 1 / -1;          /* stretch across both columns... */
      justify-self: center;         /* ...then sit in the middle */
      width: calc(50% - 6px);       /* half the row, minus half the gap */
      box-sizing: border-box;
    }
    .label { font-size: 14px; color: #94a3b8; }
    .value { font-size: 32px; font-weight: 700; margin-top: 6px; letter-spacing: -0.5px;
             font-variant-numeric: tabular-nums; }   /* digits all the same width */

    /* Colours that mean something */
    .on  { color: #4ade80; }   /* green */
    .off { color: #6b7280; }   /* grey  */

    /* Section titles above each row of buttons */
    h2 { font-size: 16px; color: #94a3b8; margin: 20px 0 0; }

    /* Big buttons for your thumb */
    .btn {
      display: inline-block;
      padding: 14px 24px;
      margin: 8px 6px;
      font-size: 18px;
      border-radius: 10px;
      color: white;
      text-decoration: none;
    }
    .btn-on  { background: #2563eb; }
    .btn-off { background: #334155; }

    /* Fan speed buttons 0-6: small, round, all in one row */
    .speeds { display: flex; justify-content: center; gap: 6px; margin-top: 8px; }
    .speed {
      width: 40px;
      padding: 10px 0;
      border-radius: 50%;
      background: #334155;
      color: white;
      font-size: 18px;
      text-decoration: none;
    }
    .speed.current { background: #2563eb; }   /* the speed the fan is on now (picked in C++) */

    /* Small AUTO / MANUAL tag under a card's value */
    .mode { display: inline-block; margin-top: 8px; padding: 2px 10px; border-radius: 999px;
            font-size: 12px; font-weight: 600; letter-spacing: 0.5px; }
    .mode.auto   { background: #14532d; color: #4ade80; }   /* green = automatic   */
    .mode.manual { background: #78350f; color: #fbbf24; }   /* amber = you took over */

    /* Auto button under the fan speed and fan light buttons */
    .btn-auto        { display: block; width: 200px; margin: 10px auto 0; padding: 10px 0;
                       font-size: 16px; background: #334155; }
    .btn-auto.active { background: #16a34a; }               /* lit while in auto mode */
  </style>
</head>
<body>
  <h1>Room Monitor</h1>
)rawliteral";
