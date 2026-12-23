<script lang="ts">
  import type { PageProps } from './$types';

  import { goto } from '$app/navigation';
  import { resolve } from '$app/paths';
  import { onMount } from 'svelte';
  import { parseSharedBoard } from '$lib/game/notation';
  import game from '$lib/game/store.svelte';

  const { params }: PageProps = $props();

  onMount(async () => {
    try {
      if (params.board)
        await game.open({ seed: params.seed, board: parseSharedBoard(params.board) });
      else
        await game.reset(params.seed);
    }
    catch (ex) {
      console.error(ex);
    }

    await goto(resolve('/'), { replaceState: true });
  });
</script>
