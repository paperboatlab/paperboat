# What goes from app to app

What Paperboat takes from each app and gives to it.

## Simplicial

Paperboat installs Simplicial, shows its stations on the Launcher's **Stations** page, installs its toolkits as packages and builds C++ station modules. Simplicial adds its own station commands to `paperboat`. While Julix runs, its variables reach a running flow. See [Simplicial](pb:simplicial/index).

## Malachite

Malachite gives hubs: with it installed, every app can connect to one, and the Launcher sets them up. Paperboat installs Julia and Python for its cells. See [Malachite](pb:malachite/index).

## Julix

Paperboat runs Julix's Julia sessions, installs its Julia packages and keeps its settings with the others'. See [Julix](pb:julix/index).

## Articula

Paperboat runs OpenModelica as the `omc` runtime, installs Modelica libraries, and builds the module of an exported station. See [Articula](pb:articula/index).

## Cell integration

Files are linked between apps through the folder or hub: a Malachite note embeds a script, model or flow and draws it, and a results file as a card with its name ([Keep the trail in a note](workflows/keep-the-trail.md)). Clicking another app's file in an app shows a preview or opens the app ([Switch app](reference/interface.md#switch-app)).

## See also

- [Workflows](workflows/index.md)
- [The apps](apps/index.md)
