import type { Board } from './solver';

export interface SolverRequest {
  id: number;
  board: Board;
}

export interface SolverReply {
  id: number;
  winnable: boolean | null;
}

const solver = import('./solver');
let controller: AbortController | null = null;

self.addEventListener('message', async (ev: MessageEvent<SolverRequest>) => {
  controller?.abort();
  controller = new AbortController();
  const { signal } = controller;

  try {
    const { isWinnable } = await solver;
    const winnable = await isWinnable(ev.data.board, signal);
    if (signal.aborted)
      return;

    const r: SolverReply = { id: ev.data.id, winnable };
    self.postMessage(r);
  }
  catch (ex) {
    console.error('Could not solve board:', ex);
  }
});
