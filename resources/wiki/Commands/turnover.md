# TURNOVER

**Command:** `TURNOVER`
**Category overview:** [[Files and Drawings]]

Opens Create Turnover, which puts what you hand over into one ZIP file and records what went in it, to whom, and when.

Run it from the project's Home page, or with one of the project's drawings active.

---

## The form

It opens filled in. For most turnovers, check it and press **Enter**.

| Field | What it does |
| --- | --- |
| **To** | Who receives it. Starts as the project's client |
| **Send** | **Sheets, drawings and points**, **Sheets only**, **Everything in the project**, or **Same as last time** for a recipient who has had a turnover before. Tick or untick lines below to send only those |
| **File name** | The name of the ZIP file. Starts as the job number, project name and date, or named the way this recipient's last one was |
| **Prepared by** | Optional. Your company, for the contents page. **Add logo…** puts your logo at the top of the page. GoSurvey remembers both for the next turnover, in any project |

Use an SVG, PNG, JPG, BMP or GIF for the logo. It is shown on white, so choose a version with dark or coloured artwork. Click the logo to change or remove it.

Below that is everything the project can hand over. A drawing with several sheets has a button to choose which ones go in. The survey points have a list to choose the column order. Drop reports or any other file on the form to add them to this turnover only. The recipient's last column order is remembered.

## What goes in the ZIP

| Item | Contents |
| --- | --- |
| **Contents.pdf** | The page to open first: your logo, the project, its coordinate system and units, every file with its size, and a note for a drawing in another coordinate system or in local (ground) coordinates |
| **Sheets** | One PDF for each drawing, with its sheets as Plot makes them |
| **Drawings** | The DWG files |
| **Points** | The shared survey points, as CSV |
| **Files** | Other project files and the ones you added |

The ZIP is kept in the project's **Turnovers** folder. The Home page lists it under **Turnovers** and says which project files have changed since, including survey points and referenced surfaces shown on a sheet. Files you added from outside the project are not compared.

## Good to know

- Drawings and their sheets go in as last saved. A drawing with unsaved changes says so, with **Save it** beside it.
- Images and PDF underlays are not plotted. The form says when a drawing has any.
- If something cannot be written, no turnover is created and what you entered stays in the form.
- A read-only project cannot make a turnover.

---

## Related

- [[Files and Drawings]]
- [[Commands/packproject]]
- [[Command Reference]]
