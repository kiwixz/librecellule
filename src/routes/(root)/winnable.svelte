<script lang="ts">
  import type { DeepReadonly } from '$lib/deep_readonly';
  import type { Board } from '$lib/game/board';
  import type { SolverReply, SolverRequest } from '../../../contrib/solver/worker';

  import CircleCheck from '@lucide/svelte/icons/circle-check';
  import CircleX from '@lucide/svelte/icons/circle-x';
  import { onMount } from 'svelte';
  import { fade } from 'svelte/transition';
  import { isFreshDeal } from '$lib/game/rules';
  import { trustedScriptUrl } from '$lib/trusted_types';
  import solverUrl from '../../../contrib/solver/worker?worker&url';

  const props: {
    board: DeepReadonly<Board>;
  } = $props();

  const playing = $derived(props.board.tableau.some(column => column.length > 0)
    || props.board.depots.some(card => card !== null));

  let winnable: boolean | null = $state(null);
  let solveTime: number | null = $state(null);

  let solver: Worker;
  let lastId = 0;

  onMount(() => {
    solver = new Worker(trustedScriptUrl(solverUrl) as string, { type: 'module' });
    solver.onmessage = (ev: MessageEvent<SolverReply>) => {
      if (ev.data.id !== lastId)
        return;

      if (ev.data.winnable && isFreshDeal(props.board) && !navigator.userActivation.hasBeenActive) {
        solveTime = null;
        return;
      }

      winnable = ev.data.winnable;
      solveTime = ev.data.time;
    };

    return () => solver.terminate();
  });

  $effect(() => {
    if (!playing)
      return;

    const r: SolverRequest = { id: ++lastId, board: $state.snapshot(props.board) };
    solver.postMessage(r);
    winnable = null;
  });
</script>

<div class="h-10 flex items-center gap-2 pointer-events-none!" role="status">
  {#if playing && winnable !== null}
    <div class="badge border-0" class:text-[#ff938b]={!winnable} transition:fade={{ duration: 150 }}>
      {#if winnable}
        <CircleCheck /> Winnable
      {:else}
        <CircleX /> Dead end
      {/if}
    </div>
  {/if}
  {#if playing && solveTime !== null}
    <span class="text-xs">{solveTime.toFixed(1)} ms</span>
  {/if}
</div>
