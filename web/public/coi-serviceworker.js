(() => {
  if (typeof window === 'undefined') {
    self.addEventListener('install', (event) => {
      event.waitUntil(self.skipWaiting());
    });

    self.addEventListener('activate', (event) => {
      event.waitUntil(self.clients.claim());
    });

    self.addEventListener('fetch', (event) => {
      const req = event.request;
      if (req.cache === 'only-if-cached' && req.mode !== 'same-origin') {
        return;
      }

      let url;
      try {
        url = new URL(req.url);
      } catch {
        return;
      }
      if (url.origin !== self.location.origin) {
        return;
      }
      if (url.protocol !== 'http:' && url.protocol !== 'https:') {
        return;
      }

      event.respondWith(
        fetch(req)
          .then((response) => {
            if (response.status === 0) {
              return response;
            }
            const headers = new Headers(response.headers);
            headers.set('Cross-Origin-Embedder-Policy', 'require-corp');
            headers.set('Cross-Origin-Opener-Policy', 'same-origin');
            headers.set('Cross-Origin-Resource-Policy', 'same-origin');
            const body =
              response.status === 204 || response.status === 205 || response.status === 304
                ? null
                : response.body;
            return new Response(body, {
              status: response.status,
              statusText: response.statusText,
              headers,
            });
          })
          .catch((err) => {
            console.error('[coi-serviceworker] Fetch failed:', err);
            throw err;
          }),
      );
    });
    return;
  }

  const RELOAD_KEY = 'efo_coi_reloaded';
  const getReloadFlag = () => {
    try {
      return window.sessionStorage.getItem(RELOAD_KEY);
    } catch {
      return '1';
    }
  };
  const setReloadFlag = (value) => {
    try {
      window.sessionStorage.setItem(RELOAD_KEY, value);
    } catch {
      // Ignore storage errors in restricted contexts
    }
  };
  const clearReloadFlag = () => {
    try {
      window.sessionStorage.removeItem(RELOAD_KEY);
    } catch {
      // Ignore storage errors in restricted contexts
    }
  };

  if (window.crossOriginIsolated) {
    clearReloadFlag();
    return;
  }

  if (!window.isSecureContext || !('serviceWorker' in navigator)) {
    return;
  }

  const triggerReloadOnce = () => {
    if (getReloadFlag() === '1') {
      return;
    }
    setReloadFlag('1');
    window.location.reload();
  };

  const currentScript = document.currentScript;
  const swUrl =
    currentScript instanceof HTMLScriptElement && currentScript.src
      ? currentScript.src
      : new URL('./coi-serviceworker.js', window.location.href).href;

  navigator.serviceWorker.addEventListener('controllerchange', triggerReloadOnce);

  navigator.serviceWorker
    .register(swUrl)
    .then((registration) => {
      if (registration.active && !navigator.serviceWorker.controller) {
        triggerReloadOnce();
        return;
      }

      const watchWorker = (worker) => {
        if (!worker) return;
        if (worker.state === 'activated') {
          triggerReloadOnce();
          return;
        }
        worker.addEventListener('statechange', () => {
          if (worker.state === 'activated') {
            triggerReloadOnce();
          }
        });
      };

      watchWorker(registration.installing);
      watchWorker(registration.waiting);
      registration.addEventListener('updatefound', () => {
        watchWorker(registration.installing);
      });
    })
    .catch((err) => {
      console.warn('[coi-serviceworker] Registration failed, continuing without COI:', err);
    });
})();
