namespace VicePhoneWeb;

internal static class InjectScripts
{
    public const string TikTokUrl = "https://www.tiktok.com/foryou";
    public const string ShortsUrl = "https://www.youtube.com/shorts";
    public const string YouTubeUrl = "https://m.youtube.com";

    // Modern Chrome Desktop UA works reliably for YouTube Shorts & TikTok without "Open in App" hard-blocks.
    public const string DesktopUserAgent =
        "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36";

    // Modern Android Chrome UA gives m.youtube.com a genuine native smartphone layout at 360x640!
    public const string MobileUserAgent =
        "Mozilla/5.0 (Linux; Android 14; Pixel 8) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.0.0 Mobile Safari/537.36";

    /// <summary>
    /// Injected on every document load to strip chrome/banners/TikTok left sidebar, fit vertical players
    /// edge-to-edge on 360x640, style mobile YouTube cleanly, auto-unmute, and expose __vp* commands.
    /// </summary>
    public const string BootstrapJs = """
(() => {
  if (window.top !== window || window.__vpInjected) return;
  window.__vpInjected = true;
  window.__vpUserMuted = false;

  const isYT = () => /(^|\.)youtube\.com$/.test(location.hostname);
  const isMobileYT = () => location.hostname === 'm.youtube.com';
  const isShortsPage = () => isYT() && location.pathname.startsWith('/shorts');
  const isTT = () => /(^|\.)tiktok\.com$/.test(location.hostname);
  if (!isYT() && !isTT()) return;

  const CSS_BASE = `
    html, body {
      background: #000 !important;
      margin: 0 !important;
      padding: 0 !important;
      scroll-behavior: auto !important;
      scrollbar-width: none !important;
      -ms-overflow-style: none !important;
    }
    *, *::before, *::after {
      backdrop-filter: none !important;
      -webkit-backdrop-filter: none !important;
    }
    ::-webkit-scrollbar { display: none !important; width: 0 !important; height: 0 !important; }
  `;

  const CSS_SHORTS = `
    html, body { overflow: hidden !important; }
    ytd-masthead, #masthead-container, #guide, tp-yt-app-drawer,
    ytd-mini-guide-renderer, #chips-wrapper,
    #cinematics, #cinematics-container, ytd-cinematic-container-renderer, .ytp-cinematic-container,
    ytm-mobile-topbar-renderer, ytm-pivot-bar-renderer, .mobile-topbar-header {
      display: none !important;
    }
    #navigation-button-up, #navigation-button-down {
      opacity: 0 !important;
      pointer-events: none !important;
      position: fixed !important;
      width: 1px !important;
      height: 1px !important;
      overflow: hidden !important;
    }
    ytd-page-manager {
      margin-top: 0 !important;
      margin-left: 0 !important;
    }
    ytd-shorts {
      --ytd-shorts-player-height: 100vh !important;
      --ytd-shorts-player-width: 100vw !important;
    }
    ytd-reel-video-renderer {
      margin: 0 !important;
      padding: 0 !important;
      width: 100vw !important;
      height: 100vh !important;
    }
    ytd-reel-video-renderer video,
    ytm-reel-watch-sequence-renderer video {
      object-fit: cover !important;
    }
  `;

  const CSS_MOBILE_YT = `
    html, body {
      overflow-x: hidden !important;
      overflow-y: auto !important;
      background: #0f0f0f !important;
    }
    /* Leave consent dialogs and account controls usable. */
    ytm-mealbar-promo-renderer, ytm-promoted-sparkles-web-renderer,
    .upsell-dialog-lightbox,
    ytm-open-app-promo-renderer, .open-app-button,
    [class*="app-promo"] {
      display: none !important;
    }
    ytm-mobile-topbar-renderer {
      top: 0 !important;
    }
  `;

  const CSS_TIKTOK = `
    html, body { overflow: hidden !important; width: 100vw !important; max-width: 100vw !important; height: 100vh !important; }
    [data-e2e="login-modal"] [data-vp-skip] {
      display: flex !important;
      align-items: center !important;
      justify-content: center !important;
      top: 6px !important;
      right: 12px !important;
      min-width: 204px !important;
      min-height: 48px !important;
      color: #fff !important;
      background: #373737 !important;
      border-radius: 24px !important;
      cursor: pointer !important;
    }
    [data-e2e="login-modal"] [data-vp-skip]:hover { background: #565656 !important; }
    [data-e2e="login-modal"] [data-vp-skip]::after {
      content: 'Enter';
      margin-left: 9px;
      padding: 2px 5px;
      border: 1px solid #999;
      border-radius: 4px;
      font: 12px system-ui;
    }
    [data-e2e="login-modal"] [data-vp-skip="ru"]::after {
      content: 'вход  ·  Enter';
      margin-left: 4px;
      padding: 0;
      border: none;
      font: inherit;
    }
    /* The desktop birthday picker opens below the fields and gets clipped by
       the dialog footer on the phone. Open it into the space above instead. */
    [data-e2e="login-modal"]:has(#Year-options-list-container) {
      & h2 {
        font: 700 23px/1.2 system-ui !important;
        margin: 56px auto 16px !important;
      }
      & [data-e2e="select-container"] {
        min-height: 46px;
        cursor: pointer;
      }
      & [data-e2e="select-list"] {
        top: auto !important;
        bottom: calc(100% + 6px) !important;
        height: auto !important;
        max-height: 180px !important;
        overflow-y: auto !important;
        overscroll-behavior: contain;
        color-scheme: dark;
        scrollbar-width: thin !important;
      }
      & [data-e2e="select-list"]::-webkit-scrollbar {
        display: block !important;
        width: 5px !important;
      }
      & [role="option"] { min-height: 36px; }
    }
    @media (max-width: 380px) {
      [data-e2e="login-modal"]:has(#Year-options-list-container)::before {
        content: 'F7  Mouse    ·    F10  Separate window';
        position: absolute;
        top: 16px;
        left: 50px;
        right: 12px;
        text-align: center;
        white-space: pre;
        font: 600 14px/22px system-ui;
        color: #52e4e0;
        pointer-events: none;
      }
      [data-e2e="login-modal"]:has(#Year-options-list-container):lang(ru)::before {
        content: 'F7  Мышь    ·    F10  Открыть в окне';
      }
    }
    nav, aside, [role="navigation"],
    [data-e2e="nav-left"], [data-e2e="top-header"], [data-e2e="tiktok-logo"],
    [data-e2e="side-nav-skeleton"], [data-e2e*="side-nav"], #app-header,
    [class*="DivSideNav"], [class*="SideNavContainer"], [class*="SideNavPlaceholder"],
    [class*="StyledSideNav"], [class*="DivLeftContainer"], [class*="LeftNav"],
    [class*="DivHeaderContainer"], [class*="DivTopNav"], [class*="StyledTopBanner"],
    [class*="DivGetApp"], [class*="DivBottomBanner"], [class*="DivOpenApp"],
    [class*="DivFloating"], [class*="DivFooter"], [class*="Promotion"],
    [class*="DivSkipToContent"], [class*="FixedBottomContainer"] {
      display: none !important;
      width: 0 !important;
      min-width: 0 !important;
      max-width: 0 !important;
    }
    [data-vp-hidden="1"] {
      display: none !important;
      width: 0 !important;
      min-width: 0 !important;
      max-width: 0 !important;
      flex: 0 0 0px !important;
    }
    /* The desktop grid reserves a column even after its sidebar disappears. */
    #app main#main-content-homepage_hot {
      position: fixed !important;
      inset: 0 !important;
      height: 100vh !important;
      background: black !important;
    }
    #column-list-container article[id^="one-column-item-"] > div:has(> section[id^="media-card-"]) {
      justify-content: flex-start !important;
    }
    [data-vp-full="1"],
    #main-content-homepage_hot,
    [class*="DivMainContainer"], [class*="DivBodyContainer"], [class*="DivContentContainer"],
    [class*="DivVideoContainer"], [class*="DivFeedWrapper"], [class*="DivOneColumnContainer"] {
      margin-top: 0 !important;
      margin-left: 0 !important;
      margin-right: 0 !important;
      padding-top: 0 !important;
      padding-left: 0 !important;
      padding-right: 0 !important;
      top: 0 !important;
      left: 0 !important;
      right: 0 !important;
      width: 100vw !important;
      max-width: 100vw !important;
      min-width: 100vw !important;
      border-radius: 0 !important;
      gap: 0 !important;
    }
    [class*="DivBasicPlayerWrapper"] video,
    [data-e2e="feed-video"] video,
    video {
      width: 100vw !important;
      height: 100vh !important;
      object-fit: cover !important;
    }
  `;

  function buildCss() {
    if (isTT()) return CSS_BASE + CSS_TIKTOK;
    if (isShortsPage()) return CSS_BASE + CSS_SHORTS;
    if (isMobileYT() || isYT()) return CSS_BASE + CSS_MOBILE_YT;
    return CSS_BASE;
  }

  let lastCssMode = '';
  function ensureStyle() {
    const mode = isTT() ? 'tt' : (isShortsPage() ? 'shorts' : (isYT() ? 'yt' : 'base'));
    const parent = document.head || document.documentElement;
    if (!parent) return;
    let style = document.getElementById('__vp_style');
    if (!style) {
      style = document.createElement('style');
      style.id = '__vp_style';
      parent.appendChild(style);
      lastCssMode = '';
    }
    if (lastCssMode !== mode) {
      style.textContent = buildCss();
      lastCssMode = mode;
    }
  }

  function getActiveVideo() {
    const vids = Array.from(document.querySelectorAll('video'));
    if (!vids.length) return null;
    const cx = window.innerWidth * 0.5;
    const cy = window.innerHeight * 0.5;
    let best = null;
    let bestScore = -1e9;
    for (const v of vids) {
      const r = v.getBoundingClientRect();
      if (r.width < 40 || r.height < 40 || r.bottom <= 0 || r.top >= innerHeight ||
          r.right <= 0 || r.left >= innerWidth) continue;
      const vx = r.left + r.width * 0.5;
      const vy = r.top + r.height * 0.5;
      const dist = Math.hypot(vx - cx, vy - cy);
      let score = -dist + (v.paused ? 0 : 120) + (v.readyState >= 2 ? 60 : 0);
      if (score > bestScore) {
        bestScore = score;
        best = v;
      }
    }
    return best;
  }

  // React to the first usable frame instead of waiting for the popup timer.
  const isFeed = () => isShortsPage() || isTT();
  const isInactive = () => document.hidden || window.__vpSleeping;
  let firstPlaying = false;
  document.addEventListener('playing', e => {
    const v = e.target;
    if (!(v instanceof HTMLVideoElement)) return;
    if (isInactive() || loginPrompt()) { v.pause(); return; }
    if (!firstPlaying && v === getActiveVideo()) {
      firstPlaying = true;
      window.chrome?.webview?.postMessage('vp-playing');
      if (isTT()) requestAnimationFrame(() => {
        ensureStyle();
        stripTikTokSidebar(true);
      });
    }
  }, true);
  document.addEventListener('loadeddata', e => {
    const v = e.target;
    if (!(v instanceof HTMLVideoElement) || !isFeed() || isInactive() || loginPrompt() ||
        window.__vpManualPause || !v.paused || v !== getActiveVideo()) return;
    const r = v.getBoundingClientRect();
    if (r.width < 40 || r.height < 40 || r.bottom <= 0 || r.top >= innerHeight) return;
    v.play().catch(() => {});
  }, true);

  // Lightweight, zero-layout-thrashing TikTok sidebar remover:
  // Uses ONLY targeted nav selectors + shallow depth-3 walk from #app, with strict read-then-write batching!
  window.__vpLastScrollMs = 0;
  const markScrolling = () => { window.__vpLastScrollMs = Date.now(); };
  window.addEventListener('wheel', markScrolling, { passive: true, capture: true });
  window.addEventListener('scroll', markScrolling, { passive: true, capture: true });

  function stripTikTokSidebar(force) {
    if (!isTT() || !document.body || isInactive()) return;
    if (!force && (Date.now() - window.__vpLastScrollMs) < 500) return;

    const vw = window.innerWidth || 360;
    const vh = window.innerHeight || 640;

    // Fast path: if active video already fills 0..vw and no visible left nav exists, skip completely!
    const v = getActiveVideo() || document.querySelector('video');
    if (!force && v) {
      const vr = v.getBoundingClientRect();
      if (vr.left <= 2 && vr.width >= vw - 4) {
        const anyNav = document.querySelector(
          'nav:not([data-vp-hidden="1"]), aside:not([data-vp-hidden="1"]), ' +
          '[data-e2e="side-nav-skeleton"]:not([data-vp-hidden="1"]), ' +
          '[data-e2e="nav-left"]:not([data-vp-hidden="1"])'
        );
        if (!anyNav) return;
      }
    }

    // READ PASS (collect nodes first without writing attributes -> zero forced synchronous reflows!)
    const toHide = [];
    const toFull = [];

    // 1) Targeted nav anchors only (typically < 15 elements, never the whole DOM)
    const navAnchors = document.querySelectorAll(
      '[data-e2e="side-nav-skeleton"]:not([data-vp-hidden="1"]), ' +
      '[data-e2e*="side-nav"]:not([data-vp-hidden="1"]), ' +
      '[data-e2e="nav-foryou"]:not([data-vp-hidden="1"]), ' +
      '[data-e2e="nav-explore"]:not([data-vp-hidden="1"]), ' +
      '[data-e2e="nav-left"]:not([data-vp-hidden="1"]), ' +
      'nav:not([data-vp-hidden="1"]), aside:not([data-vp-hidden="1"]), [role="navigation"]:not([data-vp-hidden="1"])'
    );
    for (const a of navAnchors) {
      let cur = a;
      let strip = null;
      while (cur && cur !== document.body && cur !== document.documentElement) {
        if ((v && cur.contains(v)) || cur.id === 'app') break;
        const r = cur.getBoundingClientRect();
        if (r.width > 0 && r.width <= Math.min(180, vw * 0.45) && r.left <= 16 && r.height >= vh * 0.35) {
          strip = cur;
        }
        if (r.width > vw * 0.60) break;
        cur = cur.parentElement;
      }
      const target = strip || a;
      if (target && !(v && target.contains(v)) && target.getAttribute('data-vp-hidden') !== '1') {
        toHide.push(target);
      }
    }

    // 2) Shallow geometry check (depth <= 3 under #app — ~20 nodes max instead of 2000+!)
    const root = document.getElementById('app') || document.body;
    const queue = [];
    for (const c of root.children) queue.push([c, 1]);
    while (queue.length) {
      const [el, depth] = queue.pop();
      if (!el || el.getAttribute('data-vp-hidden') === '1') continue;
      if (v && el.contains(v)) {
        if (depth < 3) {
          for (const ch of el.children) queue.push([ch, depth + 1]);
        }
        continue;
      }
      const r = el.getBoundingClientRect();
      if (r.left <= 10 && r.width >= 32 && r.width <= 140 && r.height >= vh * 0.45) {
        toHide.push(el);
      } else if (depth < 3 && r.width > 0 && r.height >= vh * 0.35) {
        for (const ch of el.children) queue.push([ch, depth + 1]);
      }
    }

    // 3) Expand the video feed & its ancestors to flush full-width (0..100vw)
    const feedNode = v || document.querySelector('[data-e2e="recommend-list-item-container"]');
    if (feedNode) {
      let p = feedNode.parentElement;
      while (p && p !== document.documentElement) {
        if (p !== document.body) {
          const parent = p.parentElement;
          if (parent && parent !== document.documentElement) {
            for (const sib of parent.children) {
              if (sib === p || sib.contains(feedNode) || sib.getAttribute('data-vp-hidden') === '1') continue;
              const sr = sib.getBoundingClientRect();
              if (sr.left <= 12 && sr.width >= 20 && sr.width <= 160 && sr.height >= vh * 0.35) {
                toHide.push(sib);
              }
            }
          }
          if (p.getAttribute('data-vp-full') !== '1') {
            const r = p.getBoundingClientRect();
            if (r.left > 1 || (r.width > 120 && Math.abs(r.width - vw) > 2)) {
              toFull.push(p);
            }
          }
        }
        p = p.parentElement;
      }
    }

    // WRITE PASS (batched after all reads!)
    for (const el of toHide) el.setAttribute('data-vp-hidden', '1');
    for (const el of toFull) el.setAttribute('data-vp-full', '1');
  }

  // Let each site remember the choice. Never submit the first button by position.
  let declinedCookies = false;
  function declineOptionalCookies() {
    if (declinedCookies || isInactive()) return;
    let button;
    if (isYT()) {
      const onConsentPage = location.hostname === 'consent.youtube.com';
      if (onConsentPage && document.readyState !== 'complete') return;
      const root = onConsentPage ? document :
        document.querySelector('ytm-consent-bump-v2-renderer, ytd-consent-bump-v2-lightbox, ytm-consent-bump-v2-lightbox, .eom-dialog');
      if (!root) return;
      button = root.querySelector('.eom-reject button, button.eom-reject') ||
        Array.from(root.querySelectorAll('button, input[type="submit"]')).find(el =>
          /^(отклонить вс[её]|reject all|alle ablehnen|alles afwijzen|tout refuser|rechazar todo)$/i.test((el.textContent || el.value || '').trim()));
    } else {
      const banner = document.querySelector('tiktok-cookie-banner');
      if (!banner) return;
      button = Array.from((banner.shadowRoot || banner).querySelectorAll('button')).find(el =>
        /^(отклонить использование дополнительных файлов|отклонить вс[её]|отклонить$|decline optional|reject optional|decline all|reject all|decline$)/i.test(el.textContent.trim()));
    }
    if (!button || button.disabled || button.getAttribute('aria-disabled') === 'true') return;
    declinedCookies = true;
    window.chrome?.webview?.postMessage('vp-decline-optional');
    button.click();
  }

  // TikTok's "Skip" in the sign-in flow can start birthday verification.
  // Only dismiss an optional prompt with an actual close/cancel action.
  const closedPrompts = new WeakSet();
  function loginPrompt() {
    if (!isTT()) return null;
    const modal = document.querySelector('[data-e2e="login-modal"]');
    return modal?.getClientRects().length ? modal : null;
  }

  // Only the visible birthday controls support right-click as a tap. Do not
  // turn a secondary click into a submission or a click on the feed behind it.
  if (isTT()) {
    window.__vpPickerTarget = (x, y) => {
      if (isInactive()) return false;
      const target = document.elementFromPoint(x, y);
      const field = target?.closest('[data-e2e="select-container"]');
      if (!field || !field.closest('[data-e2e="login-modal"]') ||
          !field.querySelector('#Month-options-list-container, #Day-options-list-container, #Year-options-list-container'))
        return false;
      const option = target.closest('[role="option"]');
      if (!option && target.closest('[role="listbox"]')) return false;
      return (option || field).getAttribute('aria-disabled') !== 'true';
    };
  }

  function findLoginSkip(modal) {
    if (!modal || modal.querySelector('[data-e2e="next-button"]')) return null;
    for (const el of modal.querySelectorAll('button, [role="button"]')) {
      if (el.matches(':disabled, [aria-disabled="true"]') ||
          !/^(пропустить|skip|continue as guest|продолжить как гость)$/i.test(el.textContent.trim())) continue;
      const r = el.getBoundingClientRect();
      if (r.width <= 0 || r.height <= 0) continue;
      const hit = document.elementFromPoint(r.left + r.width / 2, r.top + r.height / 2);
      if (hit && el.contains(hit)) return el;
    }
    return null;
  }

  // Only an explicit user action can select the site's guest option.
  window.__vpSkipLogin = () => {
    if (isInactive() || document.activeElement?.matches('input, textarea, select, [contenteditable="true"]')) return false;
    const skip = findLoginSkip(loginPrompt());
    if (!skip) return false;
    skip.click();
    return true;
  };

  function handleLoginPrompt() {
    const modal = loginPrompt();
    if (!modal) return false;
    const video = getActiveVideo();
    if (video && !video.paused) video.pause();
    const skip = findLoginSkip(modal);
    if (skip) {
      const label = /^пропустить$/i.test(skip.textContent.trim()) ? 'ru' : '';
      if (skip.getAttribute('data-vp-skip') !== label) skip.setAttribute('data-vp-skip', label);
    }
    if (!closedPrompts.has(modal) && !document.hasFocus() &&
        !modal.querySelector('input, [data-e2e="next-button"]') &&
        modal.querySelector('[data-e2e="bottom-login"], #loginContainer')) {
      const close = modal.querySelector('[data-e2e="modal-close-inner-button"], button[aria-label="Close"], button[aria-label="Закрыть"]');
      if (close && close.getClientRects().length) {
        closedPrompts.add(modal);
        close.click();
      }
    }
    return true;
  }

  ensureStyle();
  window.addEventListener('load', declineOptionalCookies, { once: true });
  document.addEventListener('DOMContentLoaded', () => {
    ensureStyle();
    declineOptionalCookies();
    stripTikTokSidebar(true);
    if (isTT() && document.body && !window.__vpObs) {
      let timerId = 0;
      window.__vpObs = new MutationObserver(() => {
        if (timerId || isInactive()) return;
        // Debounce to 700ms so video playback / scroll DOM updates NEVER thrash the main thread!
        timerId = setTimeout(() => {
          timerId = 0;
          if (isInactive()) return;
          declineOptionalCookies();
          stripTikTokSidebar(false);
        }, 700);
      });
      const root = document.getElementById('app') || document.body;
      window.__vpObs.observe(root, { childList: true, subtree: true });
    }
  });

  function clickSafe(selectors) {
    for (const sel of selectors) {
      const el = document.querySelector(sel);
      if (el) {
        const r = el.getBoundingClientRect();
        if (r.width > 0 && r.height > 0) {
          el.click();
          return true;
        }
      }
    }
    return false;
  }

  function sendKey(key, code, keyCode) {
    const target = document.activeElement || document.body || document.documentElement;
    for (const type of ['keydown', 'keyup']) {
      target.dispatchEvent(new KeyboardEvent(type, {
        key, code, keyCode, which: keyCode, bubbles: true, cancelable: true
      }));
    }
  }

  function sendWheel(deltaY) {
    const el = document.elementFromPoint(window.innerWidth * 0.5, window.innerHeight * 0.5)
      || document.querySelector('ytm-reel-watch-sequence-renderer')
      || document.querySelector('#shorts-container')
      || document.body;
    if (el) {
      el.dispatchEvent(new WheelEvent('wheel', {
        deltaY, deltaMode: 0, bubbles: true, cancelable: true,
        clientX: window.innerWidth * 0.5, clientY: window.innerHeight * 0.5
      }));
    }
  }

  function cleanupPopups() {
    if (isInactive()) return;
    if ((Date.now() - window.__vpLastScrollMs) < 600) return;

    ensureStyle();
    declineOptionalCookies();
    if (handleLoginPrompt()) return;
    if (isTT()) stripTikTokSidebar(false);
    if (isYT()) {
      clickSafe([
        'button[aria-label*="Unmute" i]',
        '.ytp-unmute',
        'button.ytp-ad-skip-button',
        'button.ytp-skip-ad-button',
      ]);
    }

    const v = getActiveVideo();
    if (v && !window.__vpSleeping) {
      if (v.muted && !window.__vpUserMuted) {
        v.muted = false;
        v.volume = 1.0;
      }
      if (v.paused && !window.__vpManualPause && v.readyState >= 1 && (isShortsPage() || isTT() || location.pathname.startsWith('/watch'))) {
        v.play().catch(() => {});
      }
    }
  }

  setInterval(cleanupPopups, 1500);

  window.__vpNext = () => {
    if (loginPrompt()) return 'tt-dialog';
    window.__vpManualPause = false;
    window.__vpLastScrollMs = Date.now();
    if (isShortsPage()) {
      const btn = document.querySelector('#navigation-button-down button, button[aria-label*="Next video" i], button[aria-label*="Следующее" i]');
      if (btn) { btn.click(); return 'yt-btn'; }
      sendKey('ArrowDown', 'ArrowDown', 40);
      return 'yt-key';
    }
    if (isYT()) {
      window.scrollBy(0, Math.round(window.innerHeight * 0.65));
      return 'yt-scroll';
    }
    if (isTT()) {
      const btn = document.querySelector('[data-e2e="arrow-right"], button[aria-label*="Go to next" i]');
      if (btn) { btn.click(); return 'tt-btn'; }
      sendKey('ArrowDown', 'ArrowDown', 40);
      return 'tt-key';
    }
    window.scrollBy(0, 320);
    return 'generic';
  };

  window.__vpPrev = () => {
    if (loginPrompt()) return 'tt-dialog';
    window.__vpManualPause = false;
    window.__vpLastScrollMs = Date.now();
    if (isShortsPage()) {
      const btn = document.querySelector('#navigation-button-up button, button[aria-label*="Previous video" i], button[aria-label*="Предыдущее" i]');
      if (btn) { btn.click(); return 'yt-btn'; }
      sendKey('ArrowUp', 'ArrowUp', 38);
      return 'yt-key';
    }
    if (isYT()) {
      window.scrollBy(0, -Math.round(window.innerHeight * 0.65));
      return 'yt-scroll';
    }
    if (isTT()) {
      const btn = document.querySelector('[data-e2e="arrow-left"], button[aria-label*="Go to previous" i]');
      if (btn) { btn.click(); return 'tt-btn'; }
      sendKey('ArrowUp', 'ArrowUp', 38);
      return 'tt-key';
    }
    window.scrollBy(0, -320);
    return 'generic';
  };

  window.__vpTogglePlay = () => {
    if (loginPrompt()) {
      window.__vpSkipLogin();
      return 1;
    }
    const v = getActiveVideo();
    if (!v) return 0;
    if (v.paused) {
      window.__vpManualPause = false;
      v.muted = !!window.__vpUserMuted;
      v.play().catch(() => {});
      return 0;
    } else {
      window.__vpManualPause = true;
      v.pause();
      return 1;
    }
  };

  window.__vpLike = () => {
    if (isYT()) {
      return clickSafe([
        'ytd-reel-video-renderer[is-active] #like-button button',
        'like-button-view-model button',
        '#like-button button',
        'button[aria-label*="like this video" i]',
        'button[aria-label*="Нравится" i]',
      ]);
    }
    if (isTT()) {
      return clickSafe([
        '[data-e2e="like-icon"]',
        '[data-e2e="browse-like-icon"]',
        'button[aria-label*="Like video" i]',
      ]);
    }
    return false;
  };

  window.__vpSleep = () => {
    window.__vpSleeping = true;
    for (const v of document.querySelectorAll('video')) {
      try { v.pause(); } catch {}
    }
  };

  window.__vpWake = () => {
    window.__vpSleeping = false;
    window.__vpManualPause = false;
    declineOptionalCookies();
    if (handleLoginPrompt()) return;
    const v = getActiveVideo();
    if (v) {
      try {
        v.muted = !!window.__vpUserMuted;
        v.play().catch(() => {});
      } catch {}
    }
  };

  window.__vpClickNorm = (nx, ny) => {
    const x = Math.round(nx * window.innerWidth);
    const y = Math.round(ny * window.innerHeight);
    const el = document.elementFromPoint(x, y);
    if (el) {
      el.dispatchEvent(new MouseEvent('mousedown', { clientX: x, clientY: y, bubbles: true, cancelable: true }));
      el.dispatchEvent(new MouseEvent('mouseup', { clientX: x, clientY: y, bubbles: true, cancelable: true }));
      el.click();
    }
  };
})();
""";
}
