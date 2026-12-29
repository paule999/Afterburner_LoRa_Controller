# Page tests (headless, jsdom)

Loads page/index.html in jsdom with a mock websocket, feeds it JSON like the sender does and reports script errors.

    cd test/page && npm init -y && npm install jsdom@24
    node harness_basic.js ../../page/index.html frames.json       # does it load, receive data, show values, any errors?
    node harness_scenarios.js ../../page/index.html               # link page / home page switching and link-status rows

Canvas drawing is stubbed, so this checks logic and errors, not looks: always look at the real page on a phone as well.
