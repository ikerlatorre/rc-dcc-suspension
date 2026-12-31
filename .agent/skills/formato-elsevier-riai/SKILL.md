---
name: formato-elsevier-riai
description: >-
  Reglas completas de maquetación, tipografía, estilos de Microsoft Word,
  unidades SI, ecuaciones, figuras, tablas y citas bibliográficas del formato
  científico Elsevier / RIAI (basado en formato_word__elsevier v4.docx).
  Activar siempre que se redacte, revise, estructure o convierta un informe
  técnico o artículo académico que deba seguir la plantilla Elsevier a doble columna.
---

# Skill Editorial: Formato Científico Elsevier / RIAI (`formato-elsevier-riai`)

Utiliza esta skill como guía maestra siempre que redactes o maquetes un documento técnico siguiendo la plantilla oficial `formato_word__elsevier v4.docx` (formato *Camera Ready Copy*, CRC).

---

## 1. Configuración de Página, Márgenes y Columnas

El documento debe prepararse listo para impresión/PDF sin alterar tamaños de fuente ni interlineados para forzar más texto.

| Parámetro | Valor Obligatorio | Notas Técnicas (Word / OpenXML) |
| :--- | :---: | :--- |
| **Tamaño de página** | A4 (`21,0 × 29,7 cm`) | Orientación vertical |
| **Margen superior** | `1,5 cm` | Primera página y resto (`~850–879 twips` en portada, `1134 twips` en cuerpo según cabecera) |
| **Margen inferior** | `2,0 cm` | Primera página y resto (`1134 twips`) |
| **Márgenes izquierdo y derecho** | `1,3 cm` | Primera página y resto (`737 twips`) |
| **Extensión máxima** | **Máximo 12 páginas** | Incluye resumen, figuras, tablas, referencias y apéndices |
| **Distribución de columnas** | 1 col. (portada) + 2 col. (cuerpo) | Espaciado entre columnas de `0,6 cm` (`340 twips`) |
| **Última página** | Columnas equilibradas | Insertar salto de sección continuo al final del documento para igualar la altura de ambas columnas |

### Estructura de Secciones de Word
1. **Sección 1 (1 columna):** Cabecera con logos/referencia de revista o asignatura, Título del artículo, Autores, Afiliaciones, línea divisoria horizontal superior, `Resumen`, `Palabras Clave` y línea divisoria horizontal inferior.
2. **Sección 2 (salto continuo a 2 columnas):** Cuerpo numerado (`1. Introducción`, ..., `N. Conclusiones`), `English Summary` (`Abstract` + `Keywords`), `Agradecimientos`, `Referencias` y `Apéndices`.
3. **Sección 3 (salto continuo al final):** Permite equilibrar automáticamente la altura de las dos columnas de la última página.

---

## 2. Mapa de Estilos Oficiales de Word (`formato_word__elsevier v4.docx`)

Cuando se genere o edite el `.docx` a partir de la plantilla base, deben emplearse exactamente los estilos definidos en `word/styles.xml`:

| Elemento del Documento | Nombre de Estilo (`styleId`) | Tipografía y Formato |
| :--- | :--- | :--- |
| **Título del artículo** | `TipoTituloRIAI` (`icsmtitle`) | Times New Roman `15 pt` (normal, centrado, Tipo Título; evitar acrónimos salvo inevitables) |
| **Autores** | `icsmauthors` | Times New Roman `13 pt` centrado, superíndices `a, b` para afiliaciones y `*` para autor en correspondencia |
| **Afiliaciones** | `icsmaddresses` | Times New Roman `8 pt` cursiva centrado (centro, universidad, dirección, país) |
| **Nota de correspondencia** | `icsmfootnote` | Times New Roman `8 pt`, al pie de la columna izquierda de la página 1 (`* Autor en correspondencia. Correos electrónicos...`) |
| **Título "Resumen"** | `icsmabstracttitle` | Times New Roman `9 pt` negrita, alineado a la izquierda |
| **Texto del Resumen** | `icsmabstract` | Times New Roman `9 pt` justificado, sangría primera línea `0,42 cm` |
| **Palabras Clave** | `icsmkeywords` | Etiqueta *Palabras Clave:* en cursiva + 5 a 10 palabras clave separadas por comas (`8 pt` justificado) |
| **Sección nivel 1** | `TipoSeccinRIAI` / `icsmheading1` | Times New Roman `9,5–10 pt` negrita, numeración decimal (`1. Introducción`, `2. ...`) |
| **Subsección nivel 2** | `TipoSubseccinRIAI` / `SubsectionTitle` | Times New Roman `9,5–10 pt` cursiva, numeración decimal (`1.1. Subsección`, `2.1. ...`) |
| **Subsección nivel 3** | *Cursiva sin negrita* | Times New Roman `10 pt` cursiva, espaciado ligero antes/después |
| **Cuerpo de texto** | `icsmbodytext` | Times New Roman `10 pt` justificado, sangría primera línea `0,42 cm` (`240 twips`). **Usar cursiva para enfatizar; nunca subrayar.** |
| **Pie de figura** | `TipoFiguraRIAI` | Times New Roman `8 pt` justificado, colocado **debajo** de la figura (`Figura 1: Descripción...`). Si ocupa **una sola línea**, alinear a la izquierda (nunca centrado). |
| **Título de tabla** | `TipoTablaRIAI` | Times New Roman `8 pt` centrado, colocado **encima** de la tabla (`Tabla 1: Descripción...`). |
| **Ecuaciones** | `Equation` | Times New Roman `10 pt`, tabulación al margen derecho con número entre paréntesis `(1)`, `(2)` |
| **Referencias** | `TipoReferenciasRIAI` + `icsmreferences` | Times New Roman `8 pt`, sangría francesa, justificado, orden alfabético por primer autor |
| **Apéndices** | `TipoApndiceRIAI` | Times New Roman `9,5 pt` negrita (`Apéndice A. Título del apéndice.`) |
| **Encabezado (pág. 2+)** | `Encabezado` (`header1.xml`) | `Primer autor et al. / Revista o Asignatura (Año) 1–N` en `8 pt` cursiva centrado |

---

## 3. Reglas Editoriales, Científicas y de Estilo

### 3.1 Redacción, Abreviaciones y Acrónimos
- **Tono científico e impersonal:** Evitar participios ambiguos al inicio de frase (no escribir *"Utilizando (1), se calculó..."*; escribir *"El valor se calculó empleando (1)"* o *"Empleando (1) se calculó..."*).
- **Acrónimos:** Definir todas las abreviaciones y acrónimos la **primera vez que aparecen en el texto principal**, incluso si ya se definieron en el `Resumen`. Excepciones estándar que no requieren definición: `SI`, `AC`, `DC`, `IFAC`.
- **Acrónimos con puntos:** Sin espacios internos (`C.N.R.S.`, nunca `C. N. R. S.`).
- **Espaciado:** Un solo espacio tras puntos y dos puntos. Evitar notas al pie de página salvo la nota de correspondencia de la primera página.
- **Resumen vs. Conclusiones:** El `Resumen` debe redactarse al final sintetizando objetivos, método y resultados cuantitativos; las `Conclusiones` **no deben copiar el Resumen**, sino valorar la relevancia del trabajo, limitaciones y líneas futuras.

### 3.2 Unidades del Sistema Internacional (SI)
- Emplear siempre unidades del **Sistema Internacional (SI)** como unidades primarias.
- Unidades secundarias opcionales entre paréntesis; excepción permitida para identificadores comerciales normalizados (p. ej., *"pantalla de 2,8 pulgadas"*).
- No mezclar SI con CGS en ecuaciones sin indicar explícitamente las unidades de cada magnitud.
- Separar unidades compuestas mediante **punto centrado** (`N·m`, `A·m²`, `W·h`) o exponentes negativos (`m·s⁻¹`, `A·m⁻¹`).
- Separar siempre el número de su unidad con un espacio (`12 V`, `150 Hz`, `220 Ω`, `1500 µs`, `85 %`).

### 3.3 Ecuaciones Matemáticas
- Numerar consecutivamente entre paréntesis al margen derecho: `(1)`, `(2)`, `(3)`...
- Usar editor nativo de ecuaciones de Word (OMML) o tipografía matemática en línea sin opción *"Flotar sobre el texto"*.
- Escribir todos los **símbolos de variables en cursiva** (*T* para temperatura, *a_x* para aceleración longitudinal, *i* para corriente), manteniendo las **unidades y funciones en redonda** (`T` para tesla, `exp`, `max`, `clamp`).
- Definir todos los símbolos inmediatamente antes o después de la ecuación.
- Puntuar las ecuaciones como parte gramatical de la frase (coma o punto final).
- Referenciar en el cuerpo como `(1)` — **nunca** `Ec. (1)` ni `ecuación (1)` — excepto al principio de una frase: *"La ecuación (1) expresa..."*.

### 3.4 Figuras y Tablas
- **Incrustación obligatoria:** Todas las imágenes deben ir **incrustadas** dentro del `.docx` (nunca enlazadas a rutas locales) y en línea con el texto (*"Flotar sobre el texto"* deseleccionado).
- **Legibilidad de gráficos:** Etiquetas de texto en figuras entre `8 pt` y `12 pt` al tamaño final impreso.
- **Etiquetas de ejes (norma crítica Elsevier):**
  - Usar palabras o `Magnitud símbolo (unidad)`, **nunca solo el símbolo ni solo la unidad**.
  - Unidades siempre entre paréntesis, **nunca con barra de cociente**. Correcto: `Corriente (A)`, `Aceleración longitudinal ax (g)`, `Temperatura (K)`. Incorrecto: `A`, `Temperatura/K`.
  - Multiplicadores en prefijo SI o potencia entre paréntesis: `Frecuencia (kHz)` o `Frecuencia (10³ Hz)`, nunca `Frecuencia (Hz) × 1000`.
- **Tablas:** Estilo científico sobrio tipo *booktabs* (regla horizontal superior, regla bajo encabezado y regla inferior; sin líneas verticales internas innecesarias). Título `Tabla N:` centrado **encima** de la tabla; notas explicativas debajo en `8 pt`.
- **Citación obligatoria:** Toda figura (`Figura N`) y tabla (`Tabla N`) incluida en el documento debe ser citada explícitamente en el cuerpo del texto antes o junto a su aparición.

### 3.5 Citas y Referencias Bibliográficas (Autor-Año Elsevier)
- **Citas en el texto:**
  - Un autor: `(García, 2007)`
  - Dos autores: `(García y Martínez, 2008)` o `(García and Martínez, 2008)`
  - Tres o más autores: `(García et al., 2004)`
  - Múltiples obras mismo autor y año: `(Sánchez et al., 1990a, b)`
- **Correspondencia 1:1:** Todas las entradas de la sección `Referencias` deben estar citadas en el cuerpo del texto, y viceversa.
- **Ordenación:** Estrictamente alfabética por apellido del primer autor; si se repite el autor, en orden cronológico ascendente.
- **Formato de entradas (`8 pt`, sangría francesa):**
  - *Artículo de revista:* `Apellido, I., Apellido2, I., Año. Título del artículo con solo la primera palabra en mayúscula. Nombre de la Revista Volumen, págs. inicio–fin. DOI: ...`
  - *Libro:* `Apellido, I., Año. Título del libro. Editorial, Lugar de publicación.`
  - *Capítulo de libro:* `Apellido, I., Año. Título del capítulo. En: Editor, I. (Ed.), Título del libro. Editorial, Lugar de publicación, pp. inicio–fin.`
  - *Datasheet / Documentación técnica:* `Fabricante, Año. Nombre del documento o hoja de datos (Ref./Rev.). Fabricante, Lugar o URL.`

---

## 4. Orden Obligatorio de Secciones de Cierre

Tras la última sección numerada del artículo (`Conclusiones` / `Conclusiones y líneas futuras`), incluir en este orden exacto:
1. **English Summary:** Título del artículo en inglés en negrita (`10 pt`), subtítulo `Abstract` en negrita (`9 pt`), resumen traducido en inglés (`9 pt` justificado) y `Keywords:` (`8 pt`).
2. **Agradecimientos:** Breve reconocimiento institucional o de apoyo técnico (sin numerar).
3. **Referencias:** Lista alfabética autor-año (sin numerar).
4. **Apéndices (opcional):** `Apéndice A. ...`, `Apéndice B. ...` (con tablas de BOM, código relevante o documentación complementaria).

---

## 5. Lista de Verificación Previa a la Entrega (Checklist)

Antes de dar por finalizado cualquier documento con esta skill, verificar:
- [ ] Extensión total $\le 12$ páginas y columnas equilibradas en la última página.
- [ ] Márgenes exactos (`1,5 cm` arriba, `2,0 cm` abajo, `1,3 cm` izquierda/derecha) sin alterar tamaños de fuente.
- [ ] Sección de portada/resumen en 1 columna y cuerpo completo en 2 columnas.
- [ ] Ningún subrayado en el cuerpo (solo cursiva para énfasis).
- [ ] Todos los acrónimos definidos en su primera aparición en el texto principal.
- [ ] Unidades SI consistentes y ejes de figuras con formato `Magnitud (unidad)`.
- [ ] Pies de figura debajo (`Figura N:`) y títulos de tabla encima (`Tabla N:`); pies de una línea alineados a la izquierda.
- [ ] Ecuaciones numeradas consecutivamente `(1)`, `(2)`... y citadas sin `Ec.`.
- [ ] Correspondencia 1:1 entre citas autor-año del texto y lista alfabética de `Referencias`.
- [ ] Todas las imágenes incrustadas (no vinculadas) y PDF final revisado visualmente página a página.
