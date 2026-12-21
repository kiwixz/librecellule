<script lang="ts">
  import type { SolverReply, SolverRequest } from '$contrib/solver/worker';
  import type { DeepReadonly } from '$lib/deep_readonly';
  import type { Board } from '$lib/game/board';

  import CircleCheck from '@lucide/svelte/icons/circle-check';
  import CircleX from '@lucide/svelte/icons/circle-x';
  import { onMount } from 'svelte';
  import { fade } from 'svelte/transition';
  import solverUrl from '$contrib/solver/worker?worker&url';
  import { isFreshDeal } from '$lib/game/rules';
  import { trustedScriptUrl } from '$lib/trusted_types';

  const props: {
    board: DeepReadonly<Board>;
  } = $props();

  const playing = $derived(props.board.tableau.some(column => column.length > 0)
    || props.board.depots.some(card => card !== null));

  let winnable: boolean | null = $state(null);

  let solver: Worker;
  let lastId = 0;

  onMount(() => {
    solver = new Worker(trustedScriptUrl(solverUrl) as string, { type: 'module' });
    solver.onmessage = (ev: MessageEvent<SolverReply>) => {
      if (ev.data.id !== lastId)
        return;

      if (ev.data.winnable && !navigator.userActivation.hasBeenActive && isFreshDeal(props.board))
        return;

      winnable = ev.data.winnable;
    };

    return () => solver.terminate();
  });

  $effect(() => {
    ++lastId;
    winnable = null;

    if (!playing)
      return;

    const request: SolverRequest = { id: lastId, board: $state.snapshot(props.board) };
    solver.postMessage(request);
  });
</script>

<div class="h-10 flex items-center pointer-events-none!" role="status">
  {#if winnable !== null}
    <div class="badge border-0" class:text-warning={!winnable} transition:fade={{ duration: 150 }}>
      {#if winnable}
        <CircleCheck /> Winnable
      {:else}
        <CircleX /> Dead end
      {/if}
    </div>
  {/if}
</div>
