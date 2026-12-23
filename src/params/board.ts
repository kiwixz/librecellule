import type { ParamMatcher } from '@sveltejs/kit';

export const match: ParamMatcher = param =>
  /^(00|[A2-9TJQK][shdc]|-)+$/.test(param)
  && !/([A2-9TJQK][shdc]).*\1/.test(param);
