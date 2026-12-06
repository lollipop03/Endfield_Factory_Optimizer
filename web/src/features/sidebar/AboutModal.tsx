import { useEffect, useRef } from 'react';
import { UI_MESSAGES, type Language } from '@/domain';

const REPO_URL = 'https://github.com/lollipop03/Endfield_Factory_Optimizer';
const NOTICES_URL = `${REPO_URL}/blob/main/THIRD_PARTY_NOTICES.md`;

export interface AboutModalProps {
  lang: Language;
  onClose: () => void;
}

export function AboutModal({ lang, onClose }: AboutModalProps) {
  const t = UI_MESSAGES[lang];
  const closeBtnRef = useRef<HTMLButtonElement | null>(null);
  const backdropDownRef = useRef(false);
  const onCloseRef = useRef(onClose);

  useEffect(() => {
    onCloseRef.current = onClose;
  }, [onClose]);

  useEffect(() => {
    const previousFocus =
      document.activeElement instanceof HTMLElement ? document.activeElement : null;
    closeBtnRef.current?.focus();

    const onKeyDown = (event: KeyboardEvent) => {
      if (event.key === 'Escape') {
        event.preventDefault();
        onCloseRef.current();
      }
    };
    window.addEventListener('keydown', onKeyDown);
    return () => {
      window.removeEventListener('keydown', onKeyDown);
      previousFocus?.focus();
    };
  }, []);

  return (
    <div
      className="modal-backdrop"
      onPointerDown={(e) => {
        backdropDownRef.current = e.target === e.currentTarget;
      }}
      onClick={(e) => {
        if (backdropDownRef.current && e.target === e.currentTarget) {
          onClose();
        }
        backdropDownRef.current = false;
      }}
    >
      <div
        className="about-modal"
        role="dialog"
        aria-modal="true"
        aria-labelledby="about-modal-title"
      >
        <header className="about-modal-header">
          <h2 id="about-modal-title" className="about-modal-title">
            {t.aboutModalTitle}
          </h2>
          <button
            ref={closeBtnRef}
            type="button"
            className="icon-btn"
            onClick={onClose}
            aria-label={t.aboutCloseLabel}
            title={t.aboutCloseLabel}
          >
            &times;
          </button>
        </header>

        <div className="about-modal-body">
          <section className="about-section">
            <h3 className="about-section-heading">{t.aboutDisclaimerHeading}</h3>
            <p className="about-text">{t.aboutDisclaimerBody}</p>
          </section>

          <section className="about-section">
            <h3 className="about-section-heading">{t.aboutWarningHeading}</h3>
            <p className="about-text">{t.aboutWarningBody}</p>
          </section>

          <section className="about-section">
            <h3 className="about-section-heading">{t.aboutCreditsHeading}</h3>
            <ul className="about-list">
              <li>
                <a href="https://enkad.enka.network/" target="_blank" rel="noopener noreferrer">
                  EnKAD
                </a>{' '}
                — {t.aboutCreditEnkadDesc}
              </li>
              <li>
                <a
                  href="https://github.com/JamboChen/endfield-calc"
                  target="_blank"
                  rel="noopener noreferrer"
                >
                  JamboChen/endfield-calc
                </a>{' '}
                — {t.aboutCreditEndfieldCalcDesc}
              </li>
              <li>
                <a
                  href="https://github.com/rmxlinux/EndfieldData"
                  target="_blank"
                  rel="noopener noreferrer"
                >
                  rmxlinux/EndfieldData
                </a>{' '}
                — {t.aboutCreditEndfieldDataDesc}
              </li>
            </ul>
            <p className="about-text about-text-muted">{t.aboutCreditStackNote}</p>
          </section>

          <section className="about-section">
            <h3 className="about-section-heading">{t.aboutSourceHeading}</h3>
            <p className="about-text">{t.aboutSourceBody}</p>
            <div className="about-links">
              <a href={REPO_URL} target="_blank" rel="noopener noreferrer">
                {t.aboutRepoLinkLabel}
              </a>
              <span aria-hidden="true">&middot;</span>
              <a href={NOTICES_URL} target="_blank" rel="noopener noreferrer">
                {t.aboutNoticesLinkLabel}
              </a>
            </div>
          </section>
        </div>
      </div>
    </div>
  );
}
