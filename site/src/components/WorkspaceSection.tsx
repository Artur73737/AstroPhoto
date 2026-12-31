"use client";
import { useRef, useState, type KeyboardEvent } from "react";
import { publicAsset } from "@/lib/paths";
import { Reveal } from "@/components/Reveal";
import captures from "@/content/screenshots.json";

const views = [
  { id: "workspace", label: "Workspace", image: "windows-01016-workspace.png" as const, title: "Frame the field.", description: "A sky image loaded from disk fills the central preview. The camera controls stay on the left, focus tools sit on the right, and the sequence and session controls remain visible below." },
  { id: "light", label: "Light mode", image: "windows-01016-light.png" as const, title: "Inspect a narrower field.", description: "This 2.60° field was solved from a second project image. The full workspace shows the image, the position of the pole and the solve settings together in the light theme." },
  { id: "night", label: "Night mode", image: "windows-01016-night.png" as const, title: "Switch to a red display.", description: "Night mode changes the entire Windows display inside AstroPhoto, including the preview and histogram. The file on disk keeps its original colors." },
  { id: "north", label: "True North", image: "windows-01016-north.png" as const, title: "Where is the pole?", description: "AstroPhoto matched 166 stars in this demo field with a residual of 0.38 pixels RMS. The magenta marker shows the pole for the selected epoch. A geographic bearing also requires verified capture time, location and camera leveling." },
];

export function WorkspaceSection() {
  const [selected, setSelected] = useState(0);
  const tabs = useRef<HTMLDivElement>(null);
  const view = views[selected];
  const dimensions = captures.images[view.image];
  function navigate(event: KeyboardEvent<HTMLButtonElement>, index: number) {
    const next = event.key === "Home" ? 0 : event.key === "End" ? views.length - 1 : event.key === "ArrowRight" ? (index + 1) % views.length : event.key === "ArrowLeft" ? (index + views.length - 1) % views.length : null;
    if (next === null) return;
    event.preventDefault();
    setSelected(next);
    tabs.current?.querySelectorAll<HTMLButtonElement>('[role="tab"]')[next]?.focus();
  }
  return <section id="workspace" className="section-shell">
    <div className="section-eyebrow"><span>01 / Inside the application</span><span>Captured from the running app</span></div>
    <div className="section-heading"><Reveal><h2>A closer look.<br /><span className="font-serif font-normal italic">A clearer workflow.</span></h2></Reveal><p>Explore the complete Windows workspace in four views. Open any screenshot at its original 1600 × 900 resolution.</p></div>
    <div className="workspace-grid">
      <div>
        <div ref={tabs} className="view-tabs" role="tablist" aria-label="Windows workspace views">{views.map((item, index) => <button key={item.id} id={`tab-${item.id}`} role="tab" type="button" aria-selected={selected === index} aria-controls="workspace-panel" tabIndex={selected === index ? 0 : -1} onClick={() => setSelected(index)} onKeyDown={event => navigate(event,index)}>{item.label}</button>)}</div>
        <div role="tabpanel" id="workspace-panel" aria-labelledby={`tab-${view.id}`} tabIndex={0}>
          <figure className="detail-preview"><a href={publicAsset(`/screenshots/${view.image}`)} target="_blank" rel="noreferrer" aria-label={`Open full-resolution ${view.label} screenshot`}><img loading="lazy" decoding="async" key={view.image} src={publicAsset(`/screenshots/${view.image}`)} alt={`Actual application capture of AstroPhoto: ${view.label}`} width={dimensions.width} height={dimensions.height} className="detail-image" style={{maxWidth:dimensions.width,marginInline:"auto"}} /></a>
            <figcaption className="screenshot-open"><span>Full workspace · {dimensions.width} × {dimensions.height}</span><a className="text-link" href={publicAsset(`/screenshots/${view.image}`)} target="_blank" rel="noreferrer">Full resolution ↗</a></figcaption>
          </figure>
        </div>
      </div>
      <div className="detail-copy" aria-live="polite"><span className="hud-label text-[var(--accent-ink)]">{String(selected + 1).padStart(2,"0")} / Windows workspace</span><h3>{view.title}</h3><p>{view.description}</p></div>
    </div>
  </section>;
}
