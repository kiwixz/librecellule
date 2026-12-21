export const memory: WebAssembly.Memory;
export function forget(): void;
export function start_key(): number;
export function start(): number;
export function step(budget: number): number;
