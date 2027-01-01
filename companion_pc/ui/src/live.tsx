import {Button, Card, ScrollShadow, Spinner, toast} from "@heroui/react";
import {ChevronRight, CircleAlert, Copy, Gamepad2, Globe, HardDrive, Info, Languages, type LucideIcon, ScanText, Smartphone, TriangleAlert, Wifi} from "lucide-react";
import type {ReactNode} from "react";

import logo from "../../logo.png";
import {T, api, copy, type Row, type State} from "./bridge";
import {keepOpen} from "./phone";
import {UpdateCard} from "./update";

const copied = (text: string) => copy(text).then(() => toast(T("Copied"), {timeout: 1500, variant: "success"}));

export function Live({state, feed, go}: {state: State; feed: Row[]; go: (page: string) => void}) {
  const latest = feed.findLast((r) => r.kind === "tr");
  const rest = feed.filter((r) => r !== latest).reverse();
  const names: Record<string, string> = {free: T("Free"), offline: T("Offline"), auto: T("Auto")};
  const engine = (p: State["tr"]) => names[p.group] ?? p.choices.find(([c]) => c === p.provider)?.[1].replace(/ \(.*/, "") ?? p.provider;

  return (
    <main className="flex min-h-0 min-w-0 flex-1 flex-col gap-4 overflow-y-auto px-4 pt-3 pb-4 md:h-full md:overflow-visible md:ps-6 md:pe-0 md:pt-5 md:pb-0">
      <div className="flex shrink-0 items-center gap-3 md:hidden">
        <img alt="" className="w-20" draggable={false} src={logo} />
        <span className="text-[26px] leading-none font-bold tracking-tight">TranslateNX</span>
      </div>
      <div className="shrink-0 empty:hidden md:hidden"><UpdateCard update={state.update} /></div>
      <Status state={state} />

      <div className={`grid shrink-0 gap-3 md:grid-cols-[minmax(0,1fr)_13.5rem] md:pe-6 ${feed.length ? "" : "md:min-h-0 md:flex-1"}`}>
        <section className="banner relative flex min-h-52 flex-col rounded-xl p-5 md:min-h-60 md:p-6">
          {latest ? <Latest row={latest} /> : <Idle state={state} />}
        </section>
        <div className="grid grid-cols-3 gap-2 md:grid-cols-1 md:gap-3">
          <Tile icon={Languages} name={T("Translation")} value={engine(state.tr)} onPress={() => go("settings")} />
          <Tile icon={ScanText} name={T("Reading")} value={engine(state.ocr)} onPress={() => go("settings")} />
          <Tile icon={Globe} name={T("Target Language")} value={state.target || "–"} onPress={() => go("switch")} />
        </div>
      </div>

      {feed.length === 0 ? <Steps state={state} /> : <div className="flex shrink-0 flex-col md:min-h-0 md:flex-1 md:shrink">
        <header className="flex min-h-9 shrink-0 items-center justify-between md:pe-6">
          <h2 className="text-lg font-semibold tracking-tight">{T("Live translation")}</h2>
          <Button className="text-muted" size="sm" variant="ghost" onPress={() => api().clear_feed()}>{T("Clear")}</Button>
        </header>
        <ScrollShadow className="overflow-visible pt-2 md:min-h-0 md:flex-1 md:overflow-y-scroll md:pe-4 md:pb-5" size={24}>
          <div className="grid gap-3 md:grid-cols-2 min-[1040px]:grid-cols-3">
            {rest.map((r) => (r.kind === "tr" ? <Words key={r.id} row={r} /> : <Notice key={r.id} row={r} />))}
          </div>
        </ScrollShadow>
      </div>}
    </main>
  );
}

const TONE = {connected: "bg-success", waiting: "bg-warning", error: "bg-danger"};

function Status({state}: {state: State}) {
  const text = {connected: T("Switch connected"), waiting: T("Waiting for Switch"), error: T("Could not start")}[state.status];
  return (
    <header className="flex shrink-0 items-center gap-3 md:pe-6">
      <span className="relative flex size-11 shrink-0 items-center justify-center rounded-xl bg-surface-secondary">
        <Gamepad2 className="size-6" />
        <span className={`absolute -end-0.5 -top-0.5 size-3 rounded-full ring-3 ring-background ${TONE[state.status]}`} />
      </span>
      <div className="flex min-w-0 flex-1 flex-col">
        <h1 className="text-base leading-snug font-semibold max-md:line-clamp-3 max-md:leading-tight md:truncate">{text}</h1>
        {state.status === "connected" && <span className="truncate text-xs text-muted">TranslateNX V{state.version}</span>}
      </div>
      <Button className="rounded-lg bg-foreground px-3 font-semibold md:px-4 text-background" size="md" onPress={() => copied(state.address)}>
        <span dir="ltr">{state.address}</span>
        <Copy />
      </Button>
    </header>
  );
}

function Idle({state}: {state: State}) {
  if (state.status === "error") return <Center icon={<TriangleAlert className="size-9 text-danger" />} title={T("Could not start")} />;
  const on = state.status === "connected";
  return (
    <Center
      icon={on ? <Languages className="size-9" /> : <Spinner color="current" size="lg" />}
      title={on ? T("No translations yet") : T("Waiting for Switch")}
    />
  );
}

/** Henüz çeviri yokken: başlamak için gerekenler */
function Steps({state}: {state: State}) {
  const {models: m} = state;
  const steps: [LucideIcon, string, string?][] = [
    [Wifi, T("Use the same Wi-Fi as the Switch")],
    [Gamepad2, T("Translations appear here once TranslateNX is open on the Switch.")],
    state.phone ? [Smartphone, keepOpen()] : [HardDrive, `${T("Offline")}: ${!m.available ? T("Offline translation does not run on this computer") : m.missing ? m.have : T("Ready")}`,
      m.available ? T("{0} languages", 200) : undefined],
  ];
  return (
    <div className="grid shrink-0 gap-3 md:grid-cols-3 md:pe-6 md:pb-5">
      {steps.map(([Icon, text, more]) => (
        <div key={text} className="flex gap-3 rounded-xl bg-surface p-4 md:min-h-32 md:flex-col">
          <Icon className="size-5 shrink-0 text-accent" />
          <div className="flex flex-col gap-1">
            <p className="text-sm leading-snug font-medium">{text}</p>
            {more && <p className="text-xs text-muted">{more}</p>}
          </div>
        </div>
      ))}
    </div>
  );
}

export function Center({icon, title, text}: {icon: ReactNode; title: string; text?: string}) {
  return (
    <div className="m-auto flex max-w-md flex-col items-center gap-2 text-center">
      <div className="mb-2">{icon}</div>
      <p className="text-lg font-semibold">{title}</p>
      {text && <p className="text-sm whitespace-pre-line text-foreground/70">{text}</p>}
    </div>
  );
}

function Latest({row}: {row: Row}) {
  const size = row.tr.length < 70 ? "text-[26px]" : row.tr.length < 160 ? "text-xl" : "text-base";
  return (
    <>
      <div className="flex min-h-0 flex-1 flex-col gap-2.5">
        <p className="line-clamp-2 text-sm text-foreground/70" dir="auto">{row.src}</p>
        <p className={`line-clamp-4 leading-snug font-semibold tracking-tight ${size}`} dir="auto">{row.tr}</p>
      </div>
      <div className="flex items-end justify-between gap-4 pt-4">
        <dl className="flex flex-wrap gap-x-7 gap-y-1">
          {[T("Reading"), T("Translation"), T("Network")].map((name, i) => (
            <div key={name}>
              <dt className="text-xs text-foreground/60">{name}</dt>
              <dd className="text-sm font-semibold tabular-nums"><span dir="ltr">{row.ms![i]} ms</span></dd>
            </div>
          ))}
        </dl>
        <button aria-label={row.tr} className="flex size-10 shrink-0 cursor-pointer items-center justify-center rounded-lg bg-white/15 transition-colors outline-none hover:bg-white/25 focus-visible:ring-2 focus-visible:ring-white" type="button" onClick={() => copied(row.tr)}>
          <Copy className="size-[18px]" />
        </button>
      </div>
    </>
  );
}

const TILE = "cursor-pointer rounded-xl bg-surface text-start transition-colors outline-none hover:bg-surface-hover focus-visible:ring-2 focus-visible:ring-focus";

function Tile({icon: Icon, name, value, onPress}: {icon: LucideIcon; name: string; value: string; onPress: () => void}) {
  return (
    <button className={`flex min-w-0 flex-col gap-2 p-2.5 md:flex-row md:items-center md:gap-3 md:px-3.5 md:py-2.5 ${TILE}`} type="button" onClick={onPress}>
      <Icon className="size-5 shrink-0 text-accent" />
      <span className="flex w-full min-w-0 flex-1 flex-col">
        <span className="text-xs text-muted max-md:line-clamp-2 md:truncate">{name}</span>
        <span className="text-sm font-semibold max-md:line-clamp-2 max-md:text-[13px] max-md:leading-tight md:truncate">{value}</span>
      </span>
      <ChevronRight className="hidden size-4 shrink-0 md:block text-muted rtl:rotate-180" />
    </button>
  );
}

function Words({row}: {row: Row}) {
  return (
    <button className={`flex flex-col gap-1 p-4 md:min-h-28 ${TILE}`} type="button" onClick={() => copied(row.tr)}>
      <span className="line-clamp-2 w-full text-sm leading-snug font-semibold" dir="auto">{row.tr}</span>
      <span className="line-clamp-2 w-full text-xs leading-relaxed text-muted" dir="auto">{row.src}</span>
      <span className="mt-auto pt-1 text-xs text-muted tabular-nums" dir="ltr">{row.ms!.reduce((a, b) => a + b)} ms</span>
    </button>
  );
}

function Notice({row}: {row: Row}) {
  const Icon = row.error ? CircleAlert : Info;
  return (
    <Card className={`col-span-full flex-row items-start gap-3 rounded-xl px-4 py-3 ${row.error ? "bg-danger-soft" : ""}`}>
      <Icon className={`mt-0.5 size-4 shrink-0 ${row.error ? "text-danger" : "text-accent"}`} />
      <span className={`flex-1 text-sm ${row.error ? "" : "text-muted"}`} dir="auto">{row.tr}</span>
    </Card>
  );
}
