// Yalnızca iPhone uygulamasında görünen parçalar (companion_ios). Metinler i18n/en.txt "ios" bölümlerinde.
import {Button, Spinner} from "@heroui/react";
import {ArrowRight, Check, Download, type LucideIcon} from "lucide-react";

import {T, api, type Phone} from "./bridge";

/** Dar ekranda yan menünün yerini tutan alt sekmeler */
export function TabBar({items, page, go}: {items: readonly (readonly [string, LucideIcon, string])[]; page: string; go: (page: string) => void}) {
  return (
    <nav className="flex shrink-0 border-t border-separator bg-surface px-2 pt-2 pb-[max(.5rem,env(safe-area-inset-bottom))] md:hidden">
      {items.map(([id, Icon, name]) => (
        <button
          key={id} aria-current={page === id ? "page" : undefined} type="button" onClick={() => go(id)}
          className="group flex min-w-0 flex-1 flex-col items-center gap-1 rounded-lg px-0.5 text-[11px] font-medium text-muted outline-none focus-visible:ring-2 focus-visible:ring-focus aria-[current=page]:text-foreground"
        >
          <span className="flex h-8 w-14 items-center justify-center rounded-lg transition-colors group-aria-[current=page]:bg-accent group-aria-[current=page]:text-accent-foreground">
            <Icon className="size-5" />
          </span>
          <span className="line-clamp-2 w-full text-center leading-tight">{name}</span>
        </button>
      ))}
    </nav>
  );
}

export const keepOpen = () => T("Keep this app open on the screen: iPhone stops it in the background.");
export const howToUpdate = () => T("The new version is installed the same way as this one.");

/** Çevrimdışı çeviri için Apple'ın dil paketi */
export function Pack({phone: p}: {phone: Phone}) {
  if (!p.languages) return <p className="text-sm text-danger">{T("Offline translation needs iOS 18 or newer.")}</p>;
  return (
    <div className="flex flex-col gap-3 rounded-xl bg-surface-secondary p-4">
      <span className="flex items-center gap-2 text-sm font-semibold">
        <span className="truncate">{p.from}</span><ArrowRight className="size-4 shrink-0 text-muted rtl:rotate-180" /><span className="truncate">{p.to}</span>
      </span>
      {p.pack === 2 && (
        <span className="flex items-center gap-2 text-sm text-success"><Check className="size-4 shrink-0" />{T("Offline language pack ready")}</span>
      )}
      {p.pack === 0 && <span className="text-sm text-muted">{T("Offline translation is not available for this language; the free one is used.")}</span>}
      {p.pack === 1 && (
        <Button fullWidth isPending={p.busy} onPress={() => api().install_pack()}>
          {p.busy ? <Spinner color="current" size="sm" /> : <Download />}
          {p.busy ? T("Offline language pack is downloading") : T("Download language pack")}
        </Button>
      )}
      {p.error && <span className="text-sm text-danger">{p.error}</span>}
    </div>
  );
}
