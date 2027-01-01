import {AlertDialog, Button, Card, ProgressBar, Spinner, Switch} from "@heroui/react";
import {CircleCheck, Download, ExternalLink, RefreshCw, X} from "lucide-react";

import {T, api, isPhone, type State} from "./bridge";
import {howToUpdate} from "./phone";

type Update = State["update"];

const how = () => isPhone ? howToUpdate() : `${T("The app will close and open again by itself.")} ${T("Your settings and API keys are kept.")}`;
const percent = (u: Update) => `${T("Downloading")} · ${Math.floor(u.part * 100)}%`;

function Bar({update: u}: {update: Update}) {
  return (
    <ProgressBar aria-label={T("Downloading")} color="accent" size="sm" value={u.part * 100}>
      <ProgressBar.Track><ProgressBar.Fill /></ProgressBar.Track>
    </ProgressBar>
  );
}

/** Açılışta yeni sürüm bulunduysa sorar; "Sonra" denirse menüdeki kart kalır. */
export function UpdateDialog({state: {version, update: u}}: {state: State}) {
  return (
    <AlertDialog.Backdrop isOpen={u.ask && u.stage === "new"} onOpenChange={(open) => open || api().dismiss_update()}>
      <AlertDialog.Container>
        <AlertDialog.Dialog className="sm:max-w-[440px]">
          <AlertDialog.Header>
            <AlertDialog.Icon status="accent"><Download className="size-5" /></AlertDialog.Icon>
            <AlertDialog.Heading>{T("New update available!")}</AlertDialog.Heading>
          </AlertDialog.Header>
          <AlertDialog.Body className="flex flex-col gap-3">
            <p className="text-base font-semibold text-foreground"><span dir="ltr">V{version} → V{u.version} · {u.mb} MB</span></p>
            <p>{how()}</p>
            <News />
          </AlertDialog.Body>
          <AlertDialog.Footer>
            <Button variant="tertiary" onPress={() => api().dismiss_update()}>{T("Later")}</Button>
            <Button onPress={() => api().start_update()}>{T("Update Now")}</Button>
          </AlertDialog.Footer>
        </AlertDialog.Dialog>
      </AlertDialog.Container>
    </AlertDialog.Backdrop>
  );
}

function News() {
  return (
    <Button className="-ms-3 self-start text-accent" size="sm" variant="ghost" onPress={() => api().open_release()}>
      {T("What's new")}
      <ExternalLink />
    </Button>
  );
}

/** Menünün altındaki kart: bekleyen veya süren güncelleme her sayfada görünür. */
export function UpdateCard({update: u}: {update: Update}) {
  if (u.ask || !["new", "downloading", "installing"].includes(u.stage)) return null;
  return (
    <div className="flex flex-col gap-2.5 rounded-xl border border-border bg-surface p-3.5">
      <div className="flex items-start justify-between gap-2">
        <span className="flex min-w-0 flex-col gap-0.5 text-xs leading-relaxed">
          <span className="font-semibold"><span dir="ltr">TranslateNX V{u.version}</span></span>
          <span className={u.error ? "line-clamp-3 text-danger" : "text-muted"}>
            {u.stage === "downloading" ? `${percent(u)} / ${u.mb} MB` : u.stage === "installing" ? T("Installing") : u.error || T("New update available!")}
          </span>
        </span>
        {u.stage === "downloading" && (
          <Button isIconOnly aria-label={T("Cancel")} className="-me-1 -mt-1 shrink-0" size="sm" variant="ghost" onPress={() => api().cancel_update()}><X /></Button>
        )}
        {u.stage === "installing" && <Spinner size="sm" />}
      </div>
      {u.stage === "downloading" && <Bar update={u} />}
      {u.stage === "new" && <Button fullWidth size="sm" onPress={() => api().start_update()}>{T("Update Now")}</Button>}
    </div>
  );
}

export function UpdateSection({state: {version, update: u}}: {state: State}) {
  const busy = u.stage === "checking" || u.stage === "installing";
  const waiting = u.stage === "new" || u.stage === "downloading" || u.stage === "installing";
  return (
    <Card className="rounded-xl shrink-0 gap-5 p-5 md:p-6">
      <Card.Title className="text-base">{T("Updates")}</Card.Title>
      <div className="flex flex-col gap-3 rounded-xl bg-surface-secondary p-4">
        <div className="flex items-center justify-between gap-4">
          <div className="flex min-w-0 flex-col gap-0.5">
            <span className="text-sm font-medium">{T("Current Version")}: <span dir="ltr">V{version}</span></span>
            {u.stage === "checking" && <span className="text-xs text-muted">{T("Checking GitHub...")}</span>}
            {u.stage === "latest" && (
              <span className="flex items-center gap-1.5 text-xs text-success"><CircleCheck className="size-3.5 shrink-0" />{T("You are up to date!")}</span>
            )}
            {waiting && (
              <span className="text-xs text-accent">
                <span dir="ltr">V{u.version}</span> · {u.stage === "new" ? T("New update available!") : u.stage === "installing" ? T("Installing") : percent(u)}
              </span>
            )}
          </div>
          {u.stage === "downloading" ? (
            <Button className="shrink-0 bg-surface-tertiary" size="sm" variant="tertiary" onPress={() => api().cancel_update()}>{T("Cancel")}</Button>
          ) : u.stage === "new" ? (
            <Button className="shrink-0" size="sm" onPress={() => api().start_update()}><Download />{T("Update Now")}</Button>
          ) : (
            <Button className="shrink-0 bg-surface-tertiary" isPending={busy} size="sm" variant="tertiary" onPress={() => api().check_update()}>
              {busy ? <Spinner color="current" size="sm" /> : <RefreshCw />}
              {u.stage === "installing" ? T("Installing") : T("Check")}
            </Button>
          )}
        </div>
        {u.stage === "downloading" && <Bar update={u} />}
        {waiting && <p className="text-xs text-muted">{how()}</p>}
        {u.error && <p className="text-sm text-danger" dir="auto">{u.error}</p>}
        {(u.stage === "new" || u.error) && <News />}
      </div>
      <Switch isSelected={u.auto} onChange={(on) => api().set_auto_update(on)}>
        <Switch.Content className="flex w-full items-center justify-between gap-4">
          <span className="text-sm">{T("Check when the app opens")}</span>
          <Switch.Control><Switch.Thumb /></Switch.Control>
        </Switch.Content>
      </Switch>
    </Card>
  );
}
