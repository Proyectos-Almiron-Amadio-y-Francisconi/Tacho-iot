-- Mediciones periódicas del sensor ultrasónico
create table public.mediciones (
  id bigint generated always as identity primary key,
  creado_en timestamptz not null default now(),
  distancia_cm real not null,
  nivel_pct smallint not null check (nivel_pct between 0 and 100),
  estado text not null
);

-- Eventos de la tapa: apertura, vaciado o bloqueo por tacho lleno / sin medición
create table public.eventos (
  id bigint generated always as identity primary key,
  creado_en timestamptz not null default now(),
  tipo text not null check (tipo in ('apertura', 'bloqueo_lleno', 'bloqueo_sin_medicion', 'vaciado')),
  distancia_cm real
);

create index mediciones_creado_en_idx on public.mediciones (creado_en desc);
create index eventos_creado_en_idx on public.eventos (creado_en desc);

-- Seguridad (RLS): con la clave pública solo se puede agregar y leer.
alter table public.mediciones enable row level security;
alter table public.eventos enable row level security;

create policy "esp32 inserta mediciones" on public.mediciones for insert to anon with check (true);
create policy "web lee mediciones" on public.mediciones for select to anon using (true);
create policy "esp32 inserta eventos" on public.eventos for insert to anon with check (true);
create policy "web lee eventos" on public.eventos for select to anon using (true);

grant select, insert on public.mediciones, public.eventos to anon;
