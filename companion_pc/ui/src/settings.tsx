import {Button, Card, Chip, ColorSwatch, ProgressBar} from "@heroui/react";
import {Check, Cpu, Gamepad2, Globe, KeyRound, Pause, Play, ScanText, WifiOff} from "lucide-react";
import {useEffect, useRef} from "react";

import {T, api, type State, type SwitchItem} from "./bridge";
import {Center} from "./live";
import {ChoiceCards, Field, Page, Pick} from "./parts";
import {Pack} from "./phone";
import {UpdateSection} from "./update";

export function Settings({state}: {state: State}) {
  const {tr, ocr} = state;
  const extra: Record<string, [string, string]> = {azure: [T("Region"), "westeurope"], custom_ai: [T("Address"), "http://localhost:11434/v1"]};
  const save = (name: string, provider: string) => (v: string) => api().set_field(name, provider, v);

  return (
    <Page title={T("Settings")}>
      <Card className="rounded-xl shrink-0 gap-5 p-5 md:p-6">
        <Card.Title className="text-base">{T("Translation")}</Card.Title>
        <ChoiceCards
          items={[
            {id: "free", icon: Globe, title: T("Free"), detail: `${T("{0} languages", "100+")} · ${T("needs internet")}`},
            {id: "offline", icon: WifiOff, title: T("Offline"), detail: `${T("{0} languages", state.phone?.languages || (state.phone ? 20 : 200))} · ${T("works offline")}`},
            {id: "api", icon: KeyRound, title: "API", detail: "DeepL, Google, OpenAI, Gemini…"},
          ]}
          label={T("Translation")}
          value={tr.group}
          onChange={(g) => api().set_tr(g, tr.provider)}
        />
        {tr.group === "offline" && (state.phone ? <Pack phone={state.phone} /> : <Models models={state.models} />)}
        {tr.group === "api" && (
          <div key={tr.provider} className="flex flex-col gap-4">
            <Pick choices={tr.choices} label="API" value={tr.provider} onChange={(p) => api().set_tr("api", p)} />
            {tr.key != null && (
              <Field secret label={tr.provider === "custom_ai" ? T("API key (leave empty for a local server)") : T("API key")} value={tr.key} onSave={save("tr_key", tr.provider)} />
            )}
            {tr.extra != null && extra[tr.provider] && (
              <Field hint={extra[tr.provider][1]} label={extra[tr.provider][0]} value={tr.extra} onSave={save("tr_extra", tr.provider)} />
            )}
            {tr.model != null && <Field label={T("Model (empty: automatic)")} value={tr.model} onSave={save("tr_model", tr.provider)} />}
          </div>
        )}
        <Field label={T("Names to keep (Link, Zelda...)")} value={state.names} onSave={save("names", "")} />
      </Card>

      <Card className="rounded-xl shrink-0 gap-5 p-5 md:p-6">
        <div className="flex items-center justify-between">
          <Card.Title className="text-base">{T("Reading")} (OCR)</Card.Title>
          {state.gpu && <Chip color="success" size="sm" variant="soft"><Cpu className="size-3" /><Chip.Label>GPU</Chip.Label></Chip>}
        </div>
        <ChoiceCards
          items={[
            {id: "auto", icon: ScanText, title: T("Auto"), detail: `${T("works offline")} · ${T("Reads every script by itself")}`},
            {id: "api", icon: KeyRound, title: "API", detail: "Google Vision, OCR.space, Azure Vision"},
          ]}
          label={T("Reading")}
          value={ocr.group}
          onChange={(g) => api().set_ocr(g, ocr.provider)}
        />
        {ocr.group === "api" && (
          <div key={ocr.provider} className="flex flex-col gap-4">
            <Pick choices={ocr.choices} label="OCR" value={ocr.provider} onChange={(p) => api().set_ocr("api", p)} />
            <Field secret label={T("API key")} value={ocr.key ?? ""} onSave={save("ocr_key", ocr.provider)} />
            {ocr.extra != null && <Field hint="https://….azure.com" label={T("Endpoint")} value={ocr.extra} onSave={save("ocr_extra", ocr.provider)} />}
          </div>
        )}
      </Card>

      <UpdateSection state={state} />

      <Card className="shrink-0 gap-4 rounded-xl p-5 md:hidden">
        <Card.Title className="text-base">{T("App language")}</Card.Title>
        <Pick choices={[...state.languages, ["", T("System language")]]} label={T("App language")} value={state.uiLang} onChange={(c) => api().set_language(c)} />
        <span className="text-xs text-muted" dir="ltr">V{state.version} · by SertAy</span>
      </Card>
    </Page>
  );
}

function Models({models: m}: {models: State["models"]}) {
  if (!m.available) return <p className="text-sm text-danger">{T("Offline translation does not run on this computer")}</p>;
  if (!m.missing) {
    return (
      <p className="flex items-center gap-2 text-sm text-success"><Check className="size-4 shrink-0" />{T("Ready")} · {T("{0} languages", 200)} · {T("works offline")}</p>
    );
  }
  return (
    <div className="flex flex-col gap-3 rounded-xl bg-surface-secondary p-4">
      <div className="flex items-center justify-between gap-4">
        <div className="flex min-w-0 flex-col gap-0.5">
          <span className="text-sm font-medium">{m.paused ? T("Download paused") : m.text || T("Waiting for connection")}</span>
          <span className="text-xs text-muted">{m.have}</span>
        </div>
        <Button className="shrink-0" size="sm" variant="tertiary" onPress={() => api().toggle_models()}>
          {m.paused ? <Play /> : <Pause />}
          {m.paused ? T("Resume download") : T("Pause download")}
        </Button>
      </div>
      <ProgressBar aria-label={T("Downloading")} color={m.paused ? "default" : "accent"} size="sm" value={m.part * 100}>
        <ProgressBar.Track><ProgressBar.Fill /></ProgressBar.Track>
      </ProgressBar>
    </div>
  );
}

// Overlay'in kendi renkleri (main.cpp: getOverlayBoxColor, getOverlayTextColor)
const BOX: Record<string, string> = {black: "#000000", navy: "#112244", slate: "#333344", purple: "#331144", green: "#113322", white: "#ffffff"};
const TEXT: Record<string, string> = {white: "#ffffff", yellow: "#ffee33", cyan: "#44eeff", green: "#66ff66", black: "#000000"};

/** Overlay'deki örnek kutunun aynısı: seçilen stil, renk, saydamlık, yazı ve kutu boyutuyla. */
function BoxPreview({items}: {items: SwitchItem[]}) {
  const v = Object.fromEntries(items.map((i) => [i.key, i.value]));
  const classic = v.overlay_style === "classic";
  const alpha = (Number(v.overlay_opacity) || 85) / 100;
  const mix = (hex: string, a: number) => `color-mix(in srgb, ${hex} ${Math.min(100, Math.round(a * 100))}%, transparent)`;
  const [px, py] = {compact: [7, 5], large: [19, 13]}[v.overlay_box_pad] ?? [13, 9];
  const white = v.overlay_box_color === "white";
  const box = classic ? BOX[v.overlay_box_color] ?? "#000000" : "#001111";
  const auto = classic && white ? "#000000" : "#ffffff";
  const size = ({small: 14, large: 22} as Record<string, number>)[v.overlay_font_scale] ?? 18;
  const text = classic ? T("Custom Color Box") : T("Cinema Subtitle");
  return (
    <div
      className="mb-4 flex h-24 items-center justify-center overflow-hidden rounded-lg"
      style={{background: "conic-gradient(#225577 25%, #337799 0 50%, #225577 0 75%, #337799 0)"}}
    >
      <span
        className="max-w-[94%] border text-center leading-tight"
        style={{
          background: mix(box, alpha), color: TEXT[v.overlay_text_color] ?? auto, padding: `${py}px ${px}px`,
          fontSize: size, borderRadius: classic ? 0 : 6,
          borderColor: classic ? mix(white ? "#444455" : "#55bbff", alpha + 0.2) : "transparent",
        }}
      >
        {v.overlay_dual === "on" && <span className="block truncate opacity-70" style={{fontSize: Math.round(size * 0.85)}}>{T("Original Text")}</span>}
        <span className="block md:truncate">{text}</span>
      </span>
    </div>
  );
}

/** Switch'in köprüsüz kullandığı anahtarlar. Kayıtlı anahtar buraya gelmez; yenisi overlay'deki kodla gönderilir. */
function SwitchKeys({keys}: {keys: State["switch"]["keys"]}) {
  const draft = useRef<Record<string, string>>({});
  const set = (name: string) => (v: string) => void (draft.current[name] = v);
  const bad = {wrong: T("Wrong code"), invalid: T("Invalid API key")}[keys.note as string];
  useEffect(() => void (draft.current = {}), [keys.saves]);
  const send = () => {
    const {code = "", ...values} = draft.current;
    api().send_switch_keys(code, values);
  };
  return (
    <div className="flex flex-col gap-4 border-t border-separator pt-4">
      <p className="text-sm text-muted">{T("A Bridge is optional: without it, the Switch translates with your own API keys.")}</p>
      <div key={keys.saves} className="grid items-end gap-4 md:grid-cols-2">
        {keys.items.map(([id, name, has]) => (
          <Field key={id} secret hint={has ? "••••••••" : undefined} label={name} value="" onSave={set(id)} />
        ))}
        <Field label={T("Enter the 6-digit code shown on your Switch")} value="" onSave={set("code")} />
        <Button isPending={keys.note === "sending"} onPress={send}>{T("Save Changes")}</Button>
      </div>
      <p className={`text-sm ${keys.note === "closed" ? "text-danger" : "text-muted"}`}>
        {T("Code")}: {["TranslateNX", T("Translate Source"), T("API Keys")].join(" › ")}
      </p>
      {keys.items.some(([, , has]) => has) && <p className="text-sm text-muted">•••• {T("Saved. Type to replace it, or enter - to delete it")}</p>}
      {bad && <p className="text-sm text-danger">{bad}</p>}
      {keys.note === "saved" && <p className="text-sm text-success">{T("Settings Saved!")}</p>}
    </div>
  );
}

export function SwitchPage({state}: {state: State}) {
  const sw = state.switch;
  if (!sw.known) {
    return (
      <Page fixed title={T("Switch settings")}>
        <Card className="rounded-xl flex-1 justify-center p-6">
          <Center
            icon={<Gamepad2 className="size-12 text-accent" />}
            text={T("Needs TranslateNX 2.5.0 or newer on the Switch.")}
            title={T("Open the TranslateNX overlay on your Switch while this app is running; its settings will appear here.")}
          />
        </Card>
      </Page>
    );
  }
  return (
    <Page
      end={sw.online ? <Chip color="success" size="lg" variant="soft"><span className="size-1.5 rounded-full bg-current" /><Chip.Label>{T("Switch connected")}</Chip.Label></Chip> : undefined}
      title={T("Switch settings")}
    >
      <p className="text-sm text-muted">
        {sw.online ? T("Changes are applied on the Switch right away.") : T("The overlay is not connected now; changes are applied when it connects.")}
      </p>
      {sw.groups.map((g) => (
        <Card key={g.title} className="rounded-xl shrink-0 gap-0 px-5 py-5 md:px-6">
          <Card.Title className="pb-3 text-base">{g.title}</Card.Title>
          {g.items.some((i) => i.key === "overlay_style") && <BoxPreview items={g.items} />}
          {g.items.map((item) => {
            const colors = item.key === "overlay_box_color" ? BOX : item.key === "overlay_text_color" ? TEXT : undefined;
            return (
              <div key={item.key} className="flex items-center justify-between gap-4 border-t md:gap-6 border-separator py-3 last:pb-0">
                <span className="text-sm">{item.name}</span>
                <Pick
                  choices={item.options}
                  className="w-[11.5rem] shrink-0 md:w-60"
                  label={item.name}
                  mark={colors && ((v) => colors[v] && <ColorSwatch aria-label={v} className="shrink-0 ring-1 ring-border" color={colors[v]} size="xs" />)}
                  value={item.value}
                  onChange={(v) => api().set_switch(item.key, v)}
                />
              </div>
            );
          })}
          {g.items.some((i) => i.key === "ocr_api") && <SwitchKeys keys={sw.keys} />}
        </Card>
      ))}
    </Page>
  );
}
