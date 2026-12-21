import * as wasm from './solver.wasm';

export interface Card {
  rank: number;
  suit: number;
}

export interface Board {
  tableau: Readonly<Readonly<Readonly<Card>[]>[]>;
  depots: Readonly<(Readonly<Card> | null)[]>;
}

enum Result {
  Lost,
  Winnable,
  Continue,
  GaveUp,
}

const bottom = 52;
const depot = 53;
const foundation = 54;
const sliceTime = 50;
const stepBudget = 1024;

function writeKey(below: Uint8Array, board: Board): void {
  const index = (card: Readonly<Card>) => card.rank * 4 + card.suit;
  below.fill(foundation);
  for (const column of board.tableau) {
    let under = bottom;
    for (const card of column) {
      below[index(card)] = under;
      under = index(card);
    }
  }
  for (const card of board.depots) {
    if (card)
      below[index(card)] = depot;
  }
}

export async function isWinnable(board: Board, signal?: AbortSignal): Promise<boolean | null> {
  writeKey(new Uint8Array(wasm.memory.buffer, wasm.start_key(), 52), board);

  try {
    let r: Result = wasm.start();
    let sliceEnd = performance.now() + sliceTime;
    while (r === Result.Continue) {
      if (performance.now() > sliceEnd) {
        await new Promise(resolve => setTimeout(resolve));
        if (signal?.aborted)
          return null;
        sliceEnd = performance.now() + sliceTime;
      }
      r = wasm.step(stepBudget);
    }
    return r === Result.GaveUp ? null : r === Result.Winnable;
  }
  catch (ex) {
    wasm.forget();
    throw ex;
  }
}
