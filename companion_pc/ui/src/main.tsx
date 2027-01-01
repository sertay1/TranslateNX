import "./app.css";

import {Button, I18nProvider, ProgressBar, Toast} from "@heroui/react";
import {Gamepad2, Languages, Pause, Play, SlidersHorizontal} from "lucide-react";
import {useEffect, useState} from "react";
import {createRoot} from "react-dom/client";

import {T, api, isPhone, setTexts, type Snapshot, type State} from "./bridge";
import {Live} from "./live";
import logo from "../../logo.png";
import {Pick} from "./parts";
import {TabBar} from "./phone";
import {Settings, SwitchPage} from "./settings";
import {UpdateCard, UpdateDialog} from "./update";

function App({first}: {first: Snapshot}) {
  const [snap, setSnap] = useState(first);
  const [page, setPage] = useState(isPhone ? location.hash.slice(1) || "live" : "live");
  useEffect(() => {
    window.tnxPush = (part) => setSnap((s) => ({...s, ...part}));
    if (isPhone) window.webkit!.messageHandlers!.bridge!.postMessage('{"name":"boot"}');  // sayfa kurulurken gelen değişiklik kaçmasın
  }, []);

  const {state, feed, texts} = snap;
  setTexts(texts.table);
  const rtl = texts.lang === "ar" || texts.lang === "fa";
  useEffect(() => {
    document.documentElement.lang = texts.lang;
    document.documentElement.dir = rtl ? "rtl" : "ltr";
  }, [texts.lang, rtl]);

  const nav = [["live", Languages, T("Live translation")], ["settings", SlidersHorizontal, T("Settings")], ["switch", Gamepad2, T("Switch settings")]] as const;
  return (
    <I18nProvider locale={texts.lang}>
      <div className="glow flex h-full flex-col pt-[env(safe-area-inset-top)] md:flex-row">
        <aside className="hidden w-60 md:flex shrink-0 flex-col gap-1 ps-5 pt-5 pb-5">
          <div className="flex flex-col gap-2 ps-2 pb-6">
            <img alt="" className="w-28" draggable={false} src={logo} />
            <span className="text-[26px] leading-none font-bold tracking-tight">TranslateNX</span>
          </div>
          <nav className="flex flex-col gap-1">
            {nav.map(([id, Icon, name]) => (
              <button
                key={id} aria-current={page === id ? "page" : undefined} type="button" onClick={() => setPage(id)}
                className="group relative flex min-h-11 cursor-pointer items-center gap-3 rounded-lg px-2 py-1.5 text-start text-sm font-medium text-muted transition-colors outline-none hover:text-foreground focus-visible:ring-2 focus-visible:ring-focus aria-[current=page]:text-foreground"
              >
                <span className="absolute inset-y-2.5 -start-5 w-1 rounded-e-full bg-accent opacity-0 group-aria-[current=page]:opacity-100" />
                <span className="flex size-8 shrink-0 items-center justify-center rounded-lg bg-surface-secondary group-aria-[current=page]:bg-accent group-aria-[current=page]:text-accent-foreground">
                  <Icon className="size-[18px]" />
                </span>
                {name}
              </button>
            ))}
          </nav>
          <div className="mt-auto flex flex-col gap-3">
            <UpdateCard update={state.update} />
            {!state.phone && state.models.available && state.models.missing && <Download models={state.models} />}
            <Pick choices={[...state.languages, ["", T("System language")]]} label={T("App language")} value={state.uiLang} onChange={(c) => api().set_language(c)} />
            <span className="px-1 text-xs text-muted" dir="ltr">V{state.version} · by SertAy</span>
          </div>
        </aside>
        {page === "live" && <Live feed={feed} go={setPage} state={state} />}
        {page === "settings" && <Settings state={state} />}
        {page === "switch" && <SwitchPage state={state} />}
        <TabBar go={setPage} items={nav} page={page} />
      </div>
      <UpdateDialog state={state} />
      <Toast.Provider placement={isPhone ? "top" : "bottom"} />
    </I18nProvider>
  );
}

/** Çevrimdışı modeller inerken menünün altındaki kart */
function Download({models: m}: {models: State["models"]}) {
  return (
    <div className="flex flex-col gap-2.5 rounded-xl border border-border bg-surface p-3.5">
      <div className="flex items-start justify-between gap-2">
        <span className="line-clamp-3 text-xs leading-relaxed">{m.paused ? T("Download paused") : m.text || T("Waiting for connection")}</span>
        <Button isIconOnly aria-label={m.paused ? T("Resume download") : T("Pause download")} className="-me-1 -mt-1 shrink-0" size="sm" variant="ghost" onPress={() => api().toggle_models()}>
          {m.paused ? <Play /> : <Pause />}
        </Button>
      </div>
      <ProgressBar aria-label={T("Downloading")} color={m.paused ? "default" : "accent"} size="sm" value={m.part * 100}>
        <ProgressBar.Track><ProgressBar.Fill /></ProgressBar.Track>
      </ProgressBar>
    </div>
  );
}

const start = () => api().boot().then((first) => createRoot(document.getElementById("root")!).render(<App first={first} />));
if (window.pywebview?.api) start();
else window.addEventListener("pywebviewready", start, {once: true});
