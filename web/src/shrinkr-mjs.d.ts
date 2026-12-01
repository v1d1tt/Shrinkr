// The Emscripten output has no types of its own.
declare module "*/shrinkr.mjs" {
  import type { ShrinkrFactory } from "./shrinkr-module.ts";
  const factory: ShrinkrFactory;
  export default factory;
}
declare module "./shrinkr.mjs" {
  import type { ShrinkrFactory } from "./shrinkr-module.ts";
  const factory: ShrinkrFactory;
  export default factory;
}
