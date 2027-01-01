// Uygulamayla konuşma. PC/Mac: app_gui.py PageApi ve App.snapshot; iPhone: companion_ios App.kt call ve snapshot
export type Choice = [string, string];
export type Row = {id: number; kind: "tr" | "notice"; src?: string; tr: string; ms?: [number, number, number]; error?: boolean};
export type Provider = {group: string; provider: string; choices: Choice[]; key: string | null; extra: string | null; model?: string | null};
export type SwitchItem = {key: string; name: string; value: string; options: Choice[]};
// iPhone'daki çevrimdışı dil paketi. pack: 2 yüklü, 1 indirilebilir, 0 desteklenmiyor
export type Phone = {languages: number; from: string; to: string; pack: 0 | 1 | 2; busy: boolean; error: string};
export type State = {
  phone?: Phone;
  version: string;
  status: "waiting" | "connected" | "error";
  address: string;
  gpu: boolean;
  languages: Choice[];
  uiLang: string;
  target: string;
  tr: Provider;
  names: string;
  ocr: Provider;
  models: {available: boolean; missing: boolean; have: string; paused: boolean; part: number; text: string};
  switch: {
    known: boolean;
    online: boolean;
    groups: {title: string; items: SwitchItem[]}[];
    keys: {items: [string, string, boolean][]; note: "" | "sending" | "saved" | "wrong" | "closed" | "invalid"; saves: number};
  };
  update: {stage: "" | "checking" | "latest" | "new" | "downloading" | "installing"; version: string; mb: number; part: number; error: string; ask: boolean; auto: boolean};
};
export type Snapshot = {texts: {lang: string; table: Record<string, string>}; state: State; feed: Row[]};

type Api = {
  boot(): Promise<Snapshot>;
  set_tr(group: string, provider: string): void;
  set_ocr(group: string, provider: string): void;
  set_field(name: string, provider: string, value: string): void;
  set_switch(key: string, value: string): void;
  send_switch_keys(code: string, values: Record<string, string>): void;
  set_language(code: string): void;
  toggle_models(): void;
  clear_feed(): void;
  check_update(): void;
  start_update(): void;
  cancel_update(): void;
  dismiss_update(): void;
  set_auto_update(on: boolean): void;
  open_release(): void;
  install_pack(): void;
};

declare global {
  interface Window {
    pywebview?: {api: Api};
    tnxPush?: (part: Partial<Snapshot>) => void;
    webkit?: {messageHandlers?: {bridge?: {postMessage(json: string): void}}};
  }
}

// iPhone: aynı işlevler ileti olarak gider, durum her zaman tnxPush ile gelir
const post = window.webkit?.messageHandlers?.bridge;
export const isPhone = !!post;
if (post) {
  const send = (name: string, args: unknown[]) => post.postMessage(JSON.stringify({name, args}));
  const boot = () => new Promise<Snapshot>((done) => {
    window.tnxPush = (s) => s.texts && s.state && s.feed && done(s as Snapshot);
    send("boot", []);
  });
  window.pywebview = {api: new Proxy({} as Api, {get: (_, name) => name === "boot" ? boot : (...args: unknown[]) => send(String(name), args)})};
  // Klavye açılınca sayfa kalan yüksekliğe sığar
  const view = window.visualViewport!;
  const fit = () => {
    document.documentElement.style.setProperty("--page", `${view.height}px`);
    window.scrollTo(0, 0);
    if (view.height < window.innerHeight - 100) document.activeElement?.scrollIntoView({block: "center"});
  };
  view.addEventListener("resize", fit);
}

export const api = () => window.pywebview!.api;

let table: Record<string, string> = {};
export const setTexts = (t: Record<string, string>) => (table = t);
export const T = (text: string, arg?: string | number) => {
  const out = table[text] || text;
  return arg === undefined ? out : out.replace("{0}", String(arg));
};

export async function copy(text: string) {
  try {
    await navigator.clipboard.writeText(text);
  } catch {
    const box = document.createElement("textarea");
    box.value = text;
    document.body.append(box);
    box.select();
    document.execCommand("copy");
    box.remove();
  }
}
