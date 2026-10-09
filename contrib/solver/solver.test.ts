import type { Board } from './solver';

import { expect, suite, test } from 'vitest';
import { isWinnable } from './solver';

function parseBoard(tableau: string[], depots: string): Board {
  const card = (text: string) => ({ rank: 'A23456789TJQK'.indexOf(text[0]), suit: 'shdc'.indexOf(text[1]) });
  return {
    tableau: tableau.map(column => column.split(' ').map(card)),
    depots: depots.split(' ').map(text => text === '__' ? null : card(text)),
  };
}

suite('solver', () => {
  test('some deals should be winnable', async () => {
    const board = parseBoard([
      '5h 8d 4h As 7d 5c 8s',
      '3h 6h Kc 4d Jc 8h 7s',
      'Qh Ah 3d 8c 2h Ks Kh',
      'Td Jd 6c Kd 3c Js 6s',
      '9c Qs 2d Qc Th 5s',
      '4c 3s Ac Qd Ts Tc',
      'Ad 9h 2c 9s 6d Jh',
      '9d 2s 4s 7h 7c 5d',
    ], '__ __ __ __');

    expect(await isWinnable(board)).toBe(true);
  });

  test('filling the last depot should lose a game that needs it', async () => {
    const before = parseBoard(['9s Ts', '9h Th', '9d Td', '9c Tc', 'Js Qs', 'Jh Qh', 'Jd Qd', 'Jc Qc Kc'], 'Ks Kh Kd __');
    expect(await isWinnable(before)).toBe(true);

    const after = parseBoard(['9s Ts', '9h Th', '9d Td', '9c Tc', 'Js Qs', 'Jh Qh', 'Jd Qd', 'Jc Qc'], 'Ks Kh Kd Kc');
    expect(await isWinnable(after)).toBe(false);
  });

  test('dead ends should be seen while moves are left', async () => {
    const board = parseBoard(['9s Ts', '9h Th', '9d Td', '9c Tc', 'Js Qs', 'Jh Qh', 'Jd Qd', 'Jc Qc 8c 7c'], 'Ks Kh Kd Kc');

    expect(await isWinnable(board)).toBe(false);
  });
});
