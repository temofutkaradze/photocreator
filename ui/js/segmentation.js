// SPDX-License-Identifier: AGPL-3.0-or-later
/** Automatic masking runs in the native C++ host. One job at a time; photos never leave the computer. */
let nextJob = Date.now();
export class Segmenter {
  cancel() { if (this.active) this.active.cancel(); }
  async run(input, quality, progress, device = 'cpu') {
    this.details = '';
    this.cancel();
    const job = ++nextJob, controller = new AbortController();
    const active = { cancel: () => {
      controller.abort();
      fetch(`/api/cancel?job=${job}`, { method: 'POST' }).catch(() => {});
    } };
    this.active = active;
    let finished = false;
    const poll = setInterval(async () => {
      try {
        const state = await (await fetch(`/api/progress?job=${job}`, { signal: controller.signal })).json();
        // A late answer must not overwrite the "mask ready" message.
        if (!finished && !controller.signal.aborted && state.stage !== 'waiting')
          progress({ downloading: state.stage === 'download', percent: state.percent >= 0 ? state.percent : null });
      } catch { /* the next tick tries again */ }
    }, 300);
    let timedOut = false;
    const timeout = setTimeout(() => { timedOut = true; active.cancel(); }, 600000);
    try {
      const response = await fetch(`/api/segment?job=${job}&w=${input.width}&h=${input.height}&quality=${quality === 'detail' ? 'detail' : 'compact'}&device=${device === 'gpu' ? 'gpu' : 'cpu'}`,
        { method: 'POST', body: input.rgba, signal: controller.signal });
      if (!response.ok) throw Error(`Automatic masking failed: ${(await response.text()).slice(0, 350)} Use an imported mask or manual correction.`);
      const used = response.headers.get('X-Device'), note = response.headers.get('X-Device-Note')?.trim();
      if (device === 'gpu') this.details = used === 'gpu' ? ' (graphics card)' : ` (processor; graphics card not used${note ? ': ' + note : ''})`;
      const alpha = new Uint8Array(await response.arrayBuffer());
      if (controller.signal.aborted) throw new DOMException('Processing cancelled', 'AbortError');
      return alpha;
    } catch (error) {
      if (timedOut) throw Error('Masking timed out. Your photographs and previous mask are safe. Try Compact mode, import a mask, or paint it manually.');
      throw error;
    } finally {
      finished = true;
      clearInterval(poll); clearTimeout(timeout);
      if (this.active === active) this.active = null;
    }
  }
}
