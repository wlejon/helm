/**
 * Session lock: a full-screen overlay over the blurred wallpaper with the
 * clock and a password field checked by bro.cred. Fails closed: without a
 * working authentication service the session stays locked.
 */

import { h, $, api, everyMinute, fmtTime, fmtDateLong, initials } from './util.js';
import { icon } from './icons.js';
import { settings } from './settings.js';

export class LockController {
  constructor(shell) {
    this.shell = shell;
    this.isLocked = false;
    this.busy = false;
    this.requestedAt = 0;
    this.stopClock = null;
    this.onKeyCapture = (e) => {
      if (!this.isLocked) return;
      const inLock = this.el && e.target && this.el.contains(e.target);
      if (e.key === 'Tab') {
        e.preventDefault();
        e.stopPropagation();
        const focusables = [this.input, this.submitBtn].filter(Boolean);
        const idx = focusables.indexOf(document.activeElement);
        const next = idx < 0 ? 0 : (idx + (e.shiftKey ? focusables.length - 1 : 1)) % focusables.length;
        if (focusables[next]) focusables[next].focus();
        return;
      }
      if (!inLock) {
        e.preventDefault();
        e.stopPropagation();
        if (this.input) this.input.focus();
      }
    };
  }

  get username() {
    return this.shell.username;
  }

  init() {
    this.el = $('#lock-screen');
    this.render();
    this.stopClock = everyMinute(() => this.renderClock());
    settings.watch('use24h', () => this.renderClock());
    const seat = api('seat');
    if (seat && typeof seat.addEventListener === 'function') {
      // logind answers our own seat.lock() with a Lock signal; one landing
      // after a quick unlock must not lock the screen again.
      seat.addEventListener('lock', () => {
        if (Date.now() - this.requestedAt < 3000) return;
        this.lock({ fromSeat: true });
      });
    }
  }

  render() {
    this.timeEl = h('div.lock-time');
    this.dateEl = h('div.lock-date.micro');
    this.input = h('input.lock-input#lock-password', {
      type: 'password', autocomplete: 'current-password', 'aria-label': 'Password',
    });
    // Our own prompt: the engine hides placeholders while an input has focus.
    this.ghost = h('span.lock-ghost', 'Enter password');
    this.input.addEventListener('input', () => this.syncGhost());
    this.submitBtn = h('button.lock-go#lock-submit', { type: 'submit', title: 'Unlock' }, icon('arrow-right'));
    this.errorEl = h('div.lock-error.hidden#lock-error-msg');
    this.form = h('form.lock-form#lock-form',
      h('div.lock-field', h('span.lock-field-glyph', icon('lock')), h('div.lock-entry', this.ghost, this.input), this.submitBtn),
      this.errorEl);
    this.form.addEventListener('submit', (e) => {
      e.preventDefault();
      this.verify(this.input.value);
    });
    this.el.replaceChildren(
      h('div.lock-bg#lock-bg'),
      h('div.lock-scrim'),
      h('div.lock-top', this.dateEl, this.timeEl),
      h('div.lock-auth',
        h('div.avatar.lock-avatar', h('span.avatar-in', initials(this.username))),
        h('div.lock-user#lock-username', this.username),
        this.form),
      h('div.lock-foot.micro', icon('lock'), h('span', this.shell.hostname ? `Locked · ${this.shell.hostname}` : 'Locked')));
    this.renderClock();
  }

  syncGhost() {
    this.ghost.classList.toggle('hidden', this.input.value.length > 0);
  }

  renderClock() {
    const now = new Date();
    if (this.timeEl) this.timeEl.textContent = fmtTime(now, settings.get('use24h')).replace(/ [AP]M$/, '');
    if (this.dateEl) this.dateEl.textContent = fmtDateLong(now);
  }

  lock({ fromSeat = false } = {}) {
    if (this.isLocked) return;
    this.isLocked = true;
    document.body.classList.add('screen-locked');
    this.shell.closeTransient();
    if (this.shell.settingsApp && this.shell.settingsApp.isOpen) this.shell.settingsApp.close();
    if (this.shell.frames && typeof this.shell.frames.hideControls === 'function') this.shell.frames.hideControls();
    if (this.shell.prompts && this.shell.prompts.isOpen) this.shell.prompts.close();
    window.addEventListener('keydown', this.onKeyCapture, true);
    // The lock owns input: as the Windows shell this raises the shell over
    // the applications' windows with the keyboard, or the password field
    // never sees a key.
    this.shell.setModalActive('lock', true);
    $('#lock-bg', this.el).style.backgroundImage = this.shell.wallpaper.css();
    this.renderClock();
    this.errorEl.classList.add('hidden');
    this.input.value = '';
    this.syncGhost();
    this.el.classList.remove('hidden', 'leaving');
    this.el.classList.add('entering');
    setTimeout(() => this.el.classList.remove('entering'), 400);
    setTimeout(() => this.input.focus(), 0);
    const seat = sessionSeat();
    if (!fromSeat && seat && typeof seat.lock === 'function') {
      this.requestedAt = Date.now();
      try { seat.lock(); } catch (_) {}
    }
  }

  unlock() {
    this.isLocked = false;
    window.removeEventListener('keydown', this.onKeyCapture, true);
    document.body.classList.remove('screen-locked');
    this.shell.setModalActive('lock', false);
    this.input.value = '';
    this.syncGhost();
    this.errorEl.classList.add('hidden');
    this.el.classList.add('leaving');
    setTimeout(() => {
      if (!this.isLocked) this.el.classList.add('hidden');
      this.el.classList.remove('leaving');
    }, 300);
    if (this.shell.prompts) this.shell.prompts.showNext();
    const seat = sessionSeat();
    if (seat && typeof seat.unlock === 'function') {
      try { seat.unlock(); } catch (_) {}
    }
  }

  async verify(password) {
    if (this.busy) return false;
    const cred = typeof bro !== 'undefined' && bro ? bro.cred : null;
    if (!cred || typeof cred.authenticate !== 'function') {
      this.showError('Authentication service unavailable');
      return false;
    }
    this.busy = true;
    this.form.classList.add('busy');
    try {
      const res = cred.authenticate(this.username, password);
      const ok = res && typeof res.then === 'function' ? await res : !!res;
      if (ok) {
        this.unlock();
        return true;
      }
      this.showError('Incorrect password');
      return false;
    } catch (err) {
      console.warn('helm: authentication error:', err);
      this.showError('Authentication failed');
      return false;
    } finally {
      this.busy = false;
      this.form.classList.remove('busy');
    }
  }

  showError(msg) {
    this.errorEl.textContent = msg;
    this.errorEl.classList.remove('hidden');
    this.input.value = '';
    this.syncGhost();
    this.form.classList.remove('shake');
    // Restart the animation on repeated failures.
    void this.form.offsetWidth;
    this.form.classList.add('shake');
    setTimeout(() => this.form.classList.remove('shake'), 450);
    this.input.focus();
  }

  destroy() {
    if (this.stopClock) this.stopClock();
  }
}

/**
 * bro.seat, except under test: a headless run or HELM_TEST must not lock or
 * unlock the real login session of whoever runs it.
 */
function sessionSeat() {
  const testing = (typeof process !== 'undefined' && process.env && process.env.HELM_TEST)
    || typeof screenshot === 'function';
  return testing ? null : api('seat');
}
