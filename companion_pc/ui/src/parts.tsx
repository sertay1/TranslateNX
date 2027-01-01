import {Autocomplete, Description, InputGroup, Label, ListBox, Radio, RadioGroup, SearchField, Select, TextField, useFilter} from "@heroui/react";
import type {LucideIcon} from "lucide-react";
import {Eye, EyeOff} from "lucide-react";
import {type ReactNode, useEffect, useRef, useState} from "react";

import {isPhone, type Choice} from "./bridge";

export function Page({title, end, children, fixed}: {title: string; end?: ReactNode; children: ReactNode; fixed?: boolean}) {
  return (
    <main className="flex min-h-0 min-w-0 flex-1 flex-col md:h-full">
      <header className="flex shrink-0 flex-wrap items-center justify-between gap-x-4 gap-y-2 px-4 pt-4 pb-3 md:px-6 md:pt-6 md:pb-4">
        <h1 className="text-2xl font-semibold tracking-tight">{title}</h1>
        {end}
      </header>
      <div className={`flex min-h-0 flex-1 flex-col gap-3 px-4 pb-4 md:ps-6 md:pb-5 ${fixed ? "md:pe-6" : "overflow-y-auto md:overflow-y-scroll"}`}>{children}</div>
    </main>
  );
}

type PickProps = {choices: Choice[]; value: string; onChange: (v: string) => void; label: string; className?: string; mark?: (v: string) => ReactNode};

/** Kısa listede Select, uzun listede (diller, sağlayıcılar) aramalı Autocomplete. */
export function Pick({choices, value, onChange, label, className, mark}: PickProps) {
  const {contains} = useFilter({sensitivity: "base"});
  const items = choices.map(([id, name]) => (
    <ListBox.Item key={id} id={id || "@auto"} textValue={name}>
      {mark?.(id)}
      <span className="truncate">{name}</span>
      <ListBox.ItemIndicator />
    </ListBox.Item>
  ));
  const pick = (k: unknown) => k != null && onChange(k === "@auto" ? "" : String(k));
  const name = choices.find(([id]) => id === value)?.[1] ?? value;
  const shown = (
    <span className="flex min-w-0 items-center gap-2">
      {mark?.(value)}
      <span className="truncate">{name || "–"}</span>
    </span>
  );

  if (choices.length <= 12) {
    return (
      <Select aria-label={label} className={className} value={value || "@auto"} variant="secondary" onChange={pick}>
        <Select.Trigger>
          <Select.Value>{() => shown}</Select.Value>
          <Select.Indicator />
        </Select.Trigger>
        <Select.Popover>
          <ListBox>{items}</ListBox>
        </Select.Popover>
      </Select>
    );
  }
  return (
    <Autocomplete aria-label={label} className={className} selectionMode="single" value={value || "@auto"} variant="secondary" onChange={pick}>
      <Autocomplete.Trigger>
        <Autocomplete.Value>{() => shown}</Autocomplete.Value>
        <Autocomplete.Indicator />
      </Autocomplete.Trigger>
      <Autocomplete.Popover>
        <Autocomplete.Filter filter={contains}>
          <SearchField aria-label={label} autoFocus={!isPhone} variant="secondary">
            <SearchField.Group>
              <SearchField.SearchIcon />
              <SearchField.Input />
              <SearchField.ClearButton />
            </SearchField.Group>
          </SearchField>
          <ListBox className="max-h-72 overflow-y-auto">{items}</ListBox>
        </Autocomplete.Filter>
      </Autocomplete.Popover>
    </Autocomplete>
  );
}

export type CardChoice = {id: string; icon: LucideIcon; title: string; detail: string};

export function ChoiceCards({label, items, value, onChange}: {label: string; items: CardChoice[]; value: string; onChange: (v: string) => void}) {
  return (
    <RadioGroup aria-label={label} value={value} variant="secondary" onChange={onChange}>
      <div className={`grid gap-3 [&>*]:mt-0 ${items.length === 3 ? "md:grid-cols-3" : "md:grid-cols-2"}`}>
        {items.map(({id, icon: Icon, title, detail}) => (
          <Radio key={id} className="h-full" value={id}>
            <Radio.Content className="relative flex h-full w-full flex-row items-center justify-start gap-3 rounded-xl border border-transparent bg-surface-secondary p-4 md:flex-col md:items-start transition-colors hover:bg-surface-tertiary data-[selected=true]:border-accent data-[selected=true]:bg-accent-soft">
              <Radio.Control className={`absolute end-4 top-4 ${id === value ? "" : "ring-1 ring-white/25"}`}>
                <Radio.Indicator />
              </Radio.Control>
              <Icon className={`size-6 shrink-0 ${id === value ? "text-accent" : "text-muted"}`} />
              <span className="flex min-w-0 flex-col gap-1 pe-7 text-start md:pe-0">
                <span className="text-sm font-semibold">{title}</span>
                <Description className="text-xs leading-relaxed">{detail}</Description>
              </span>
            </Radio.Content>
          </Radio>
        ))}
      </div>
    </RadioGroup>
  );
}

/** Yazarken değil, durunca ya da kutudan çıkınca kaydeder: yarım anahtarla istek gitmesin. */
export function Field({label, value, onSave, secret, hint}: {label: string; value: string; onSave: (v: string) => void; secret?: boolean; hint?: string}) {
  const [text, setText] = useState(value);
  const [open, setOpen] = useState(false);
  const saved = useRef(value);
  const latest = useRef({text, onSave});
  latest.current = {text, onSave};
  const flush = () => {
    if (latest.current.text !== saved.current) {
      saved.current = latest.current.text;
      latest.current.onSave(latest.current.text);
    }
  };
  useEffect(() => {
    const t = setTimeout(flush, 800);
    return () => clearTimeout(t);
  }, [text]);
  useEffect(() => flush, []);

  return (
    <TextField fullWidth value={text} variant="secondary" onBlur={flush} onChange={setText}>
      <Label>{label}</Label>
      <InputGroup fullWidth variant="secondary">
        <InputGroup.Input
          autoComplete="off" dir="auto" placeholder={hint} spellCheck={false} type={secret && !open ? "password" : "text"}
          onKeyDown={(e) => e.key === "Enter" && flush()}
        />
        {secret && (
          <InputGroup.Suffix>
            <button aria-label={label} className="cursor-pointer text-muted hover:text-foreground" tabIndex={-1} type="button" onClick={() => setOpen(!open)}>
              {open ? <EyeOff className="size-4" /> : <Eye className="size-4" />}
            </button>
          </InputGroup.Suffix>
        )}
      </InputGroup>
    </TextField>
  );
}
