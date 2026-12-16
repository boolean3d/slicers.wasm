// video-in-place.js: a tutorial video a program asks to open plays in place, over the program in this tab, instead of
// opening YouTube in a new tab.
// Bambu Studio's Home > User Manual > Quick Start Tutorial cards (resources/web/homepage3/js/wiki.js openVideoUrl) send the
// program "common_openurl" with https://www.youtube.com/watch?v=<id>; the program hands it to wxLaunchDefaultBrowser,
// which in the browser port is window.open(url, '_blank', 'noopener,noreferrer') (the wx patch's openUrl). On the
// desktop that is the system browser; in a tab it left the slicer for a YouTube page with its menus and other videos.
// Any program's YouTube link goes the same way (OrcaSlicer and the brand slicers share the wx patch).
//
// The page is cross-origin isolated (COEP require-corp, needed for the slicing threads) and YouTube's player sends no
// COEP, so a plain frame of it is refused. A credentialless frame (Chromium 110+, HTMLIFrameElement.credentialless) may
// hold it: the player loads without the visitor's cookies, which a tutorial does not need. A browser without
// credentialless frames gets the player alone in a small window of its own (still no YouTube menus, still playing at once).
// Every other address goes to the browser's window.open as before.
// Close: the X, a press outside the player, or Esc; closing removes the frame, which stops the video.
(function () {
  if (typeof document === 'undefined' || window.B3D_VIDEO) return;
  window.B3D_VIDEO = true;

  // { id, start } of a YouTube video address, else null
  function videoOf(url) {
    var u;
    try { u = new URL(String(url)); } catch (e) { return null; }
    if (u.protocol !== 'https:' && u.protocol !== 'http:') return null;
    var host = u.hostname.replace(/^(www|m)\./, ''), id = null;
    if (host === 'youtube.com' || host === 'youtube-nocookie.com') {
      var m = /^\/(?:embed|shorts|live)\/([\w-]{6,})/.exec(u.pathname);
      id = m ? m[1] : (u.pathname === '/watch' ? u.searchParams.get('v') : null);
    } else if (host === 'youtu.be') {
      id = u.pathname.slice(1).split('/')[0];
    }
    if (!id || !/^[\w-]{6,20}$/.test(id)) return null;
    var t = u.searchParams.get('t') || u.searchParams.get('start') || '', start = 0;
    var tm = /^(?:(\d+)h)?(?:(\d+)m)?(?:(\d+)s?)?$/.exec(t);
    if (t && tm) start = (+(tm[1] || 0)) * 3600 + (+(tm[2] || 0)) * 60 + (+(tm[3] || 0));
    return { id: id, start: start };
  }
  function playerUrl(v) {
    return 'https://www.youtube-nocookie.com/embed/' + encodeURIComponent(v.id) + '?autoplay=1&rel=0&playsinline=1'
      + (v.start ? '&start=' + v.start : '');
  }

  var CSS = '#b3d-video{position:fixed;inset:0;z-index:2147483600;background:rgba(0,0,0,.72);display:flex;align-items:center;'
    + 'justify-content:center}'
    + '#b3d-video .b3dv-box{position:relative;width:min(92vw,calc((92vh - 44px) * 16 / 9),1280px);aspect-ratio:16/9;background:#000;'
    + 'border-radius:8px;box-shadow:0 12px 48px rgba(0,0,0,.6)}'
    + '#b3d-video iframe{position:absolute;inset:0;width:100%;height:100%;border:0;border-radius:8px}'
    + '#b3d-video .b3dv-x{position:absolute;top:-40px;right:0;width:34px;height:34px;border:0;border-radius:17px;cursor:pointer;'
    + 'background:rgba(255,255,255,.14);color:#fff;font:22px/34px sans-serif;padding:0}'
    + '#b3d-video .b3dv-x:hover,#b3d-video .b3dv-x:focus-visible{background:rgba(255,255,255,.3);outline:none}';
  var shown = null;

  function close() {
    if (!shown) return;
    var s = shown; shown = null;
    window.removeEventListener('keydown', s.key, true);
    if (s.root.parentNode) s.root.parentNode.removeChild(s.root);   // the frame goes with it: the video stops
  }
  function show(v) {
    close();
    if (!document.getElementById('b3d-video-css')) {
      var st = document.createElement('style'); st.id = 'b3d-video-css'; st.textContent = CSS; document.head.appendChild(st);
    }
    var root = document.createElement('div'); root.id = 'b3d-video';
    root.setAttribute('role', 'dialog'); root.setAttribute('aria-modal', 'true'); root.setAttribute('aria-label', 'Video');
    var box = document.createElement('div'); box.className = 'b3dv-box';
    var f = document.createElement('iframe');
    f.credentialless = true; f.setAttribute('credentialless', '');   // before src: decided when the frame navigates
    f.setAttribute('allow', 'autoplay; encrypted-media; picture-in-picture; fullscreen');
    f.setAttribute('allowfullscreen', '');
    f.setAttribute('referrerpolicy', 'strict-origin-when-cross-origin');   // YouTube's player wants to know the site
    f.setAttribute('title', 'Video');
    f.src = playerUrl(v);
    var x = document.createElement('button'); x.className = 'b3dv-x'; x.type = 'button'; x.textContent = '×';
    x.setAttribute('aria-label', 'Close video'); x.title = 'Close (Esc)';
    x.addEventListener('click', close);
    box.appendChild(f); box.appendChild(x); root.appendChild(box);
    root.addEventListener('click', function (e) { if (e.target === root) close(); });
    // the program listens on the whole page: none of the player's presses, wheel or keys reach it
    ['pointerdown', 'pointerup', 'pointermove', 'mousedown', 'mouseup', 'mousemove', 'click', 'dblclick', 'contextmenu',
      'wheel', 'touchstart', 'touchmove', 'touchend', 'keydown', 'keyup', 'keypress'].forEach(function (t) {
      root.addEventListener(t, function (e) { e.stopPropagation(); });
    });
    var key = function (e) { if (e.key === 'Escape') { e.stopPropagation(); e.preventDefault(); close(); } };
    window.addEventListener('keydown', key, true);
    document.body.appendChild(root);
    shown = { root: root, key: key, id: v.id };
    try { x.focus(); } catch (e) { /* nothing to focus in a test page */ }
    return true;
  }

  var open = window.open;
  window.open = function (url) {
    var v = videoOf(url);
    if (v) {
      if (typeof HTMLIFrameElement !== 'undefined' && 'credentialless' in HTMLIFrameElement.prototype) { show(v); return null; }
      // no credentialless frames (Firefox, Safari): the player alone in a window of its own, over the middle of this one
      var w = Math.min(960, screen.availWidth || 960), h = Math.round(w * 9 / 16);
      var left = Math.round((window.screenX || 0) + ((window.outerWidth || w) - w) / 2);
      var top = Math.round((window.screenY || 0) + ((window.outerHeight || h) - h) / 2);
      var p = open.call(window, playerUrl(v), 'b3d-video', 'popup,width=' + w + ',height=' + h + ',left=' + left + ',top=' + top);
      if (p) { try { p.opener = null; } catch (e) { /* severed already (COOP) */ } return null; }
      // the browser refused the window: the address as the program gave it
    }
    return open.apply(window, arguments);
  };
  window.B3D_VIDEO = { videoOf: videoOf, playerUrl: playerUrl, close: close, shown: function () { return shown && shown.id; } };
})();
