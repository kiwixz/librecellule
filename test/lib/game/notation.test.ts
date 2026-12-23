import fc from 'fast-check';
import { expect, suite, test } from 'vitest';
import { formatBoard, formatCard, formatCells, formatSharedBoard, formatTableau, parseBoard, parseCard, parseCells, parseSharedBoard, parseTableau } from '$lib/game/notation';
import * as arbitraries from './arbitraries';

suite('notation', () => {
  test('cards should parse to their rank and suit', () => {
    expect(parseCard('As')).toEqual({ rank: 0, suit: 0 });
    expect(parseCard('2h')).toEqual({ rank: 1, suit: 1 });
    expect(parseCard('3d')).toEqual({ rank: 2, suit: 2 });
    expect(parseCard('9c')).toEqual({ rank: 8, suit: 3 });
    expect(parseCard('Ts')).toEqual({ rank: 9, suit: 0 });
    expect(parseCard('Jh')).toEqual({ rank: 10, suit: 1 });
    expect(parseCard('Qd')).toEqual({ rank: 11, suit: 2 });
    expect(parseCard('Kc')).toEqual({ rank: 12, suit: 3 });
  });

  test('invalid cards should throw', () => {
    for (const text of ['', 'A', 'AS', 'as', '1s', '10s', 'As '])
      expect(() => parseCard(text), text).toThrow('Invalid card');
  });

  test('formatted cards should parse back to the same card', () => {
    fc.assert(fc.property(arbitraries.card, (card) => {
      expect(parseCard(formatCard(card))).toEqual(card);
    }));
  });

  test('cells should parse card by card', () => {
    expect(parseCells('As __ Kc __')).toEqual([
      { rank: 0, suit: 0 },
      null,
      { rank: 12, suit: 3 },
      null,
    ]);
  });

  test('formatted cells should parse back to the same cards', () => {
    fc.assert(fc.property(arbitraries.cells, (cells) => {
      expect(parseCells(formatCells(cells))).toEqual(cells);
    }));
  });

  test('tableaus should parse column by column', () => {
    expect(parseTableau(['Ks Qh', '', '', '', 'Jd', '', 'Tc', 'As'])).toEqual([
      [{ rank: 12, suit: 0 }, { rank: 11, suit: 1 }],
      [],
      [],
      [],
      [{ rank: 10, suit: 2 }],
      [],
      [{ rank: 9, suit: 3 }],
      [{ rank: 0, suit: 0 }],
    ]);
  });

  test('formatted tableaus should parse back to the same board', () => {
    fc.assert(fc.property(arbitraries.tableau, (tableau) => {
      expect(parseTableau(formatTableau(tableau))).toEqual(tableau);
    }));
  });

  test('boards should parse zone by zone', () => {
    expect(parseBoard({
      depots: '__ 2h __ Qd',
      foundations: 'As __ Kc __',
      tableau: ['Ks Qh', '', '', '', 'Jd', '', 'Tc', 'As'],
    })).toEqual({
      depots: [null, { rank: 1, suit: 1 }, null, { rank: 11, suit: 2 }],
      foundations: [{ rank: 0, suit: 0 }, null, { rank: 12, suit: 3 }, null],
      tableau: [
        [{ rank: 12, suit: 0 }, { rank: 11, suit: 1 }],
        [],
        [],
        [],
        [{ rank: 10, suit: 2 }],
        [],
        [{ rank: 9, suit: 3 }],
        [{ rank: 0, suit: 0 }],
      ],
    });
  });

  test('formatted boards should parse back to the same board', () => {
    fc.assert(fc.property(arbitraries.board, (board) => {
      expect(parseBoard(formatBoard(board))).toEqual(board);
    }));
  });

  test('shared boards should list the depots, the foundations and then the columns', () => {
    expect(parseSharedBoard('002h00Qd-As00Kc00-KsQh----Jd--Tc-As')).toEqual(parseBoard({
      depots: '__ 2h __ Qd',
      foundations: 'As __ Kc __',
      tableau: ['Ks Qh', '', '', '', 'Jd', '', 'Tc', 'As'],
    }));
  });

  test('formatted shared boards should parse back to the same board', () => {
    fc.assert(fc.property(arbitraries.board, (board) => {
      expect(parseSharedBoard(formatSharedBoard(board))).toEqual(board);
    }));
  });
});
